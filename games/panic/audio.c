#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Clean-room Space Panic (Universal 1980) audio synthesizer (BSD-3-Clause).
 * Reference specification: MAME src/mame/universal/cosmic.cpp:47-125.
 *
 * Clocks:
 *   Main Z80 = 10,816,000 / 6 = 1,802,666.6667 Hz
 */
#define PANIC_MAIN_CLOCK_HZ  (10816000.0 / 6.0)
#define PANIC_CYC_PER_SAMPLE (PANIC_MAIN_CLOCK_HZ / (double)PANIC_AUDIO_RATE)

#define MS_TO_SAMPLES(ms) ((uint32_t)(((ms) * (double)PANIC_AUDIO_RATE) / 1000.0))

static PanicAudio *g_audio_ctx = NULL;

void panic_audio_bind(PanicAudio *a) {
    g_audio_ctx = a;
}

static void voice_start(PanicVoice *v, PanicSndKind kind, uint32_t len, uint8_t loop) {
    v->kind   = (uint8_t)kind;
    v->loop   = loop ? 1u : 0u;
    v->pos    = 0u;
    v->len    = len;
    v->phase  = 0.0;
    v->phase2 = 0.0;
}

static void voice_stop(PanicVoice *v) {
    memset(v, 0, sizeof(*v));
}

static int voice_playing(const PanicVoice *v) {
    return v->kind != PANIC_SND_NONE;
}

void panic_audio_reset(PanicAudio *a) {
    memset(&a->st, 0, sizeof(a->st));
    a->st.lfsr = 0x1FFFFu;
    a->enabled = 1;
    a->speed_ratio = 1.0;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    a->reg_writes = 0u;
    a->dac_writes = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;
    panic_audio_clear_buffers_ctx(a);
}

static float next_noise(PanicAudioSave *s) {
    uint32_t bit = ((s->lfsr >> 0) ^ (s->lfsr >> 3)) & 1u;
    s->lfsr = (s->lfsr >> 1) | (bit << 16);
    return (s->lfsr & 1u) ? 1.0f : -1.0f;
}

static float synth_voice(PanicVoice *v, double dt, float noise) {
    if (v->kind == PANIC_SND_NONE) return 0.0f;

    float t = (v->len > 0u) ? ((float)v->pos / (float)v->len) : 0.0f;
    float out = 0.0f;
    const double two_pi = 6.28318530717958647692;

    switch ((PanicSndKind)v->kind) {
        case PANIC_SND_WALK: {
            double hz = 220.0 - 80.0 * (double)t;
            v->phase += hz * dt;
            if (v->phase >= 1.0) v->phase -= 1.0;
            float sq = (v->phase < 0.5) ? 1.0f : -1.0f;
            float env = 1.0f - t;
            out = (sq * 0.65f + noise * 0.35f) * env * env * 0.32f;
            break;
        }
        case PANIC_SND_STAIRS: {
            double hz = 360.0 + 130.0 * (double)t;
            v->phase += hz * dt;
            if (v->phase >= 1.0) v->phase -= 1.0;
            float sq = (v->phase < 0.45) ? 1.0f : -1.0f;
            float env = (1.0f - t);
            out = sq * env * 0.28f;
            break;
        }
        case PANIC_SND_HANG: {
            /* Warbling alarm tone alternating 520 / 680 Hz */
            double hz = (((v->pos / 1800u) & 1u) == 0u) ? 520.0 : 680.0;
            v->phase += hz * dt;
            if (v->phase >= 1.0) v->phase -= 1.0;
            float env = (t < 0.85f) ? 1.0f : ((1.0f - t) / 0.15f);
            out = ((v->phase < 0.5) ? 1.0f : -1.0f) * env * 0.26f;
            break;
        }
        case PANIC_SND_FALLING: {
            /* Descending whistle sweep while held */
            double hz = 700.0 - 520.0 * (double)(t < 1.0f ? t : 1.0f);
            v->phase += hz * dt;
            if (v->phase >= 1.0) v->phase -= 1.0;
            out = (float)sin(v->phase * two_pi) * 0.34f;
            break;
        }
        case PANIC_SND_ESCAPING: {
            /* Rising urgency chirp/buzz */
            double hz = 300.0 + 420.0 * (double)t;
            v->phase += hz * dt;
            if (v->phase >= 1.0) v->phase -= 1.0;
            v->phase2 += 18.0 * dt;
            if (v->phase2 >= 1.0) v->phase2 -= 1.0;
            float gate = (v->phase2 < 0.65) ? 1.0f : 0.25f;
            out = ((v->phase < 0.5) ? 1.0f : -1.0f) * gate * 0.26f;
            break;
        }
        case PANIC_SND_ENEMY_DIE: {
            /* Punchy descending burst + filtered noise */
            double hz = 540.0 * (1.0 - 0.78 * (double)t) + 70.0;
            v->phase += hz * dt;
            if (v->phase >= 1.0) v->phase -= 1.0;
            float env = (1.0f - t);
            float sq = (v->phase < 0.5) ? 1.0f : -1.0f;
            out = (sq * 0.55f + noise * 0.45f) * env * 0.38f;
            break;
        }
        case PANIC_SND_PLAYER_DIE: {
            /* Dramatic multi-step descending tone + noise */
            int step = (int)(t * 8.0f);
            double hz = 620.0 - (double)step * 62.0;
            if (hz < 110.0) hz = 110.0;
            v->phase += hz * dt;
            if (v->phase >= 1.0) v->phase -= 1.0;
            float sq = (v->phase < 0.5) ? 1.0f : -1.0f;
            float env = 1.0f - t * 0.85f;
            out = (sq * 0.62f + noise * 0.38f) * env * 0.42f;
            break;
        }
        case PANIC_SND_ENEMY_LAUGH: {
            /* Rhythmic modulated "ha-ha-ha" pulsing tone */
            v->phase2 += 7.5 * dt;
            if (v->phase2 >= 1.0) v->phase2 -= 1.0;
            float gate = (v->phase2 < 0.55) ? 1.0f : 0.08f;
            double hz = 420.0 - 110.0 * v->phase2;
            v->phase += hz * dt;
            if (v->phase >= 1.0) v->phase -= 1.0;
            float env = 1.0f - t * 0.5f;
            out = ((v->phase < 0.38) ? 1.0f : -1.0f) * gate * env * 0.30f;
            break;
        }
        case PANIC_SND_EXTEND: {
            /* Bright celebratory arpeggio fanfare */
            static const double k_notes[6] = { 523.25, 659.25, 783.99, 1046.50, 783.99, 1046.50 };
            int idx = (int)(t * 6.0f);
            if (idx > 5) idx = 5;
            v->phase += k_notes[idx] * dt;
            if (v->phase >= 1.0) v->phase -= 1.0;
            float env = (t < 0.9f) ? 1.0f : ((1.0f - t) / 0.1f);
            out = ((v->phase < 0.5) ? 1.0f : -1.0f) * env * 0.30f;
            break;
        }
        case PANIC_SND_OXYGEN: {
            /* Looped low-oxygen beep: 80 ms pulse every 450 ms at ~950 Hz */
            if (t < 0.18f) {
                v->phase += 950.0 * dt;
                if (v->phase >= 1.0) v->phase -= 1.0;
                out = ((v->phase < 0.5) ? 1.0f : -1.0f) * 0.22f;
            }
            break;
        }
        case PANIC_SND_COIN: {
            /* Classic dual-tone arcade coin chime (B5 -> E6) */
            double hz = (t < 0.32f) ? 987.77 : 1318.51;
            v->phase += hz * dt;
            if (v->phase >= 1.0) v->phase -= 1.0;
            float env = (t < 0.32f) ? 1.0f : (1.0f - (t - 0.32f) / 0.68f);
            out = ((v->phase < 0.5) ? 1.0f : -1.0f) * env * 0.32f;
            break;
        }
        default:
            break;
    }

    v->pos++;
    if (v->pos >= v->len) {
        if (v->loop) {
            v->pos = 0u;
        } else {
            voice_stop(v);
        }
    }
    return out;
}

static float synthesize_sample(PanicAudioSave *s, double dt) {
    float noise = next_noise(s);
    float sum = 0.0f;

    /* 1-bit DAC (0x700A bit 7) — exact timing via catchup on every write */
    if (s->sound_enabled) {
        sum += s->dac_level ? 0.42f : -0.42f;
    }

    for (int i = 0; i < 7; i++) {
        if (s->ch[i].kind != PANIC_SND_NONE) {
            sum += synth_voice(&s->ch[i], dt, noise);
        }
    }

    return sum;
}

static void emit_sample(PanicAudio *a, float raw) {
    /* 1st-order DC-blocking high-pass filter (~20 Hz at 44.1 kHz) */
    float y = raw - a->st.hp_prev_x + 0.997f * a->st.hp_prev_y;
    a->st.hp_prev_x = raw;
    a->st.hp_prev_y = y;

    float scaled = y * 18000.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < PANIC_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

void panic_audio_catchup_ctx(PanicAudio *a, uint64_t main_cyc) {
    if (!a || !a->enabled || main_cyc <= a->st.last_main_cyc) {
        return;
    }
    uint64_t dc = main_cyc - a->st.last_main_cyc;
    a->st.last_main_cyc = main_cyc;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = PANIC_CYC_PER_SAMPLE * spd * ratio;
    double dt = 1.0 / (double)PANIC_AUDIO_RATE;

    a->st.sample_accum += (double)dc;
    while (a->st.sample_accum >= cyc_per_samp) {
        a->st.sample_accum -= cyc_per_samp;
        float raw = synthesize_sample(&a->st, dt);
        emit_sample(a, raw);
    }
}

void panic_audio_write(PanicAudio *a, uint64_t main_cyc, uint8_t offset, uint8_t val) {
    if (!a) return;
    panic_audio_catchup_ctx(a, main_cyc);
    a->reg_writes++;

    if (offset == 11u) {
        if (val == 0u) {
            for (int i = 0; i < 7; i++) {
                voice_stop(&a->st.ch[i]);
            }
        }
        a->st.sound_enabled = val ? 1u : 0u;
        return;
    }

    if (!a->st.sound_enabled) {
        return;
    }

    switch (offset) {
        case 0: /* Walk */
            if (val) voice_start(&a->st.ch[0], PANIC_SND_WALK, MS_TO_SAMPLES(38.0), 0);
            break;
        case 1: /* Enemy Die 1 */
        case 5: /* Enemy Die 2 */
            if (val) voice_start(&a->st.ch[0], PANIC_SND_ENEMY_DIE, MS_TO_SAMPLES(280.0), 0);
            break;
        case 2: /* Drop 1 / Falling */
            if (val) {
                if (!voice_playing(&a->st.ch[1])) {
                    voice_stop(&a->st.ch[2]);
                    voice_start(&a->st.ch[1], PANIC_SND_FALLING, MS_TO_SAMPLES(650.0), 0);
                }
            } else {
                voice_stop(&a->st.ch[1]);
            }
            break;
        case 3: /* Oxygen warning (looped) */
            if (val && !voice_playing(&a->st.ch[6])) {
                voice_start(&a->st.ch[6], PANIC_SND_OXYGEN, MS_TO_SAMPLES(450.0), 1);
            }
            break;
        case 4: /* Drop 2 (unused in MAME) */
            break;
        case 6: /* Hang / Trapped */
            if (val && !voice_playing(&a->st.ch[1]) && !voice_playing(&a->st.ch[3])) {
                voice_start(&a->st.ch[2], PANIC_SND_HANG, MS_TO_SAMPLES(360.0), 0);
            }
            break;
        case 7: /* Escape */
            if (val) {
                voice_stop(&a->st.ch[2]);
                voice_start(&a->st.ch[3], PANIC_SND_ESCAPING, MS_TO_SAMPLES(450.0), 0);
            } else {
                voice_stop(&a->st.ch[3]);
            }
            break;
        case 8: /* Stairs */
            if (val) voice_start(&a->st.ch[0], PANIC_SND_STAIRS, MS_TO_SAMPLES(46.0), 0);
            break;
        case 9: /* Extend / Extra life */
            if (val) {
                voice_start(&a->st.ch[4], PANIC_SND_EXTEND, MS_TO_SAMPLES(600.0), 0);
            } else {
                voice_stop(&a->st.ch[4]);
            }
            break;
        case 10: /* 1-bit DAC (Bonus music & beeps) */
            a->st.dac_level = (val & 0x80u) ? 1u : 0u;
            a->dac_writes++;
            break;
        default:
            break;
    }
}

void panic_audio_write2(PanicAudio *a, uint64_t main_cyc, uint8_t offset, uint8_t val) {
    if (!a) return;
    panic_audio_catchup_ctx(a, main_cyc);
    a->reg_writes++;

    if (!a->st.sound_enabled || !val) {
        return;
    }
    switch (offset) {
        case 0: /* Player Die */
            voice_start(&a->st.ch[0], PANIC_SND_PLAYER_DIE, MS_TO_SAMPLES(750.0), 0);
            break;
        case 1: /* Enemy Laugh */
            voice_start(&a->st.ch[5], PANIC_SND_ENEMY_LAUGH, MS_TO_SAMPLES(550.0), 0);
            break;
        default:
            break;
    }
}

void panic_audio_trigger_coin(PanicAudio *a, uint64_t main_cyc) {
    if (!a) return;
    panic_audio_catchup_ctx(a, main_cyc);
    if (a->st.sound_enabled) {
        voice_start(&a->st.ch[0], PANIC_SND_COIN, MS_TO_SAMPLES(160.0), 0);
    }
}

void panic_audio_save(const PanicAudio *a, PanicAudioSave *out) {
    *out = a->st;
}

void panic_audio_restore(PanicAudio *a, const PanicAudioSave *in) {
    a->st = *in;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    panic_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int panic_audio_open_waveout(PanicAudio *a) {
    if (a->waveout_open) return 1;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = PANIC_AUDIO_RATE;
    wfx.wBitsPerSample  = 16;
    wfx.nBlockAlign     = (WORD)(wfx.nChannels * (wfx.wBitsPerSample / 8));
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

    MMRESULT res = waveOutOpen(&a->hwo, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL);
    if (res != MMSYSERR_NOERROR) {
        fprintf(stderr, "[WARN] Could not open waveOut (err=%u); running without audio.\n", (unsigned)res);
        return 0;
    }
    memset(a->whdr, 0, sizeof(a->whdr));
    memset(a->wbuf, 0, sizeof(a->wbuf));
    for (int i = 0; i < PANIC_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(PANIC_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void panic_audio_close_waveout(PanicAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < PANIC_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void panic_audio_clear_buffers_ctx(PanicAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < PANIC_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void panic_audio_submit_ctx(PanicAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < PANIC_WAVEOUT_BUFS; i++) {
        if ((a->whdr[i].dwFlags & WHDR_DONE) == 0) queued++;
    }
    if (queued == 0) {
        const int pre_samples = 740;
        for (int p = 0; p < 2; p++) {
            WAVEHDR *hdr = &a->whdr[a->wpos];
            if ((hdr->dwFlags & WHDR_DONE) == 0) break;
            memset(a->wbuf[a->wpos], 0, (size_t)pre_samples * 2 * sizeof(int16_t));
            hdr->dwBufferLength = (DWORD)((size_t)pre_samples * 2 * sizeof(int16_t));
            hdr->dwFlags &= ~WHDR_DONE;
            waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
            a->wpos = (a->wpos + 1) % PANIC_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > PANIC_WAVEOUT_SAMPLES) ? PANIC_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % PANIC_WAVEOUT_BUFS;
        offset += chunk;
        remain -= chunk;
        queued++;
    }
    int err = queued - 3;
    if (err < -3) err = -3;
    if (err > 3) err = 3;
    a->drc_ratio = 1.0 + 0.002 * (double)err;
    a->pcm_count = 0;
}
#else
int  panic_audio_open_waveout(PanicAudio *a) { (void)a; return 0; }
void panic_audio_close_waveout(PanicAudio *a) { (void)a; }
void panic_audio_clear_buffers_ctx(PanicAudio *a) { a->pcm_count = 0; }
void panic_audio_submit_ctx(PanicAudio *a) { a->pcm_count = 0; }
#endif

int  panic_audio_open(void)            { return g_audio_ctx ? panic_audio_open_waveout(g_audio_ctx) : 0; }
void panic_audio_close(void)           { if (g_audio_ctx) panic_audio_close_waveout(g_audio_ctx); }
void panic_audio_set_muted(int muted)  { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  panic_audio_is_muted(void)        { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void panic_audio_clear_buffers(void)   { if (g_audio_ctx) panic_audio_clear_buffers_ctx(g_audio_ctx); }
void panic_audio_catchup(uint64_t cyc) { if (g_audio_ctx) panic_audio_catchup_ctx(g_audio_ctx, cyc); }
void panic_audio_submit(void)          { if (g_audio_ctx) panic_audio_submit_ctx(g_audio_ctx); }
void panic_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

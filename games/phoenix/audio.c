#include "audio.h"
#include "tms_tunes.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Phoenix audio clocks & constants from MAME phoenix.h, phoenix.cpp & phoenix_a.cpp */
#define PHOENIX_CPU_CLOCK_HZ  2750000.0
#define PHOENIX_CYC_PER_SAMP  (PHOENIX_CPU_CLOCK_HZ / (double)PHOENIX_AUDIO_RATE)

#define TMS_VMAX     32767
#define TMS_BASEFREQ 372
#define TMS_ENABLE   0x0249u /* voices 0 and 3 across both 6-voice banks */
#define TMS_SPEED    ((int)(32767.0 / 0.21))

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static PhoenixAudio *g_audio_ctx = NULL;

void phoenix_audio_bind(PhoenixAudio *a) {
    g_audio_ctx = a;
}

void phoenix_audio_init(PhoenixAudio *a) {
    memset(a, 0, sizeof(*a));

    /* Precompute CD4006 18-bit maximal-length LFSR (phoenix_a.cpp:75-90) */
    uint32_t shiftreg = 0u;
    for (int i = 0; i < (1 << (18 - 5)); i++) {
        uint32_t bits = 0u;
        for (int j = 0; j < 32; j++) {
            bits = (bits >> 1) | (shiftreg << 31);
            if (((shiftreg >> 16) & 1u) == ((shiftreg >> 17) & 1u)) {
                shiftreg = (shiftreg << 1) | 1u;
            } else {
                shiftreg <<= 1;
            }
        }
        a->poly18[i] = bits;
    }

    /* MM6221AA decays: {0.50, 0, 0, 1.05, 0, 0} */
    a->tms_decay[0] = a->tms_decay[6] = (int)(TMS_VMAX / 0.50);
    a->tms_decay[3] = a->tms_decay[9] = (int)(TMS_VMAX / 1.05);

    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    phoenix_audio_reset(a, 0);
}

void phoenix_audio_reset(PhoenixAudio *a, uint64_t cpu_cycles) {
    memset(&a->st, 0, sizeof(a->st));
    a->st.latch_a = 0x0Fu; /* Effect 2 muted (data=15) */
    a->st.latch_b = 0x0Fu; /* Effect 1 muted (data=15) */
    a->st.eff1_cv = 3.3f;
    a->st.c22_v   = 3.3f;
    a->st.last_cpu_cycles = cpu_cycles;

    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    a->ctrl_a_writes = 0u;
    a->ctrl_b_writes = 0u;
    a->melody_changes = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;
    phoenix_audio_clear_buffers_ctx(a);
}

static float step_tms(PhoenixAudio *a) {
    PhoenixAudioSave *s = &a->st;
    const int sr = PHOENIX_AUDIO_RATE;
    if (s->tms_tune_num <= 0 || s->tms_tune_num > 3) {
        return 0.0f;
    }
    const int *tune = g_mm6221_tunes[s->tms_tune_num];
    if (!tune) {
        return 0.0f;
    }

    for (int v = 0; v < 12; v++) {
        if (s->tms_vol[v] > 0 && a->tms_decay[v] > 0) {
            s->tms_vol_counter[v] -= a->tms_decay[v];
            while (s->tms_vol_counter[v] <= 0) {
                s->tms_vol_counter[v] += sr;
                if (s->tms_vol[v]-- <= 0) {
                    s->tms_freq[v] = 0;
                    s->tms_vol[v] = 0;
                    break;
                }
            }
        }
    }

    s->tms_tune_counter -= TMS_SPEED;
    if (s->tms_tune_counter <= 0) {
        int n = (-s->tms_tune_counter / sr) + 1;
        s->tms_tune_counter += n * sr;
        if ((s->tms_note_counter -= n) <= 0) {
            s->tms_note_counter += TMS_VMAX;
            if (s->tms_tune_ofs < s->tms_tune_max) {
                s->tms_shift ^= 6;
                for (int v = 0; v < 6; v++) {
                    int note = tune[s->tms_tune_ofs * 6 + v];
                    if (note) {
                        s->tms_freq[s->tms_shift + v] = note * TMS_BASEFREQ / TMS_FSCALE;
                        s->tms_vol[s->tms_shift + v] = TMS_VMAX;
                    }
                }
                s->tms_tune_ofs++;
            }
        }
    }

    int sum = 0;
    for (int v = 0; v < 12; v++) {
        if ((TMS_ENABLE & (1u << v)) && s->tms_freq[v]) {
            s->tms_counter[v] -= s->tms_freq[v];
            while (s->tms_counter[v] <= 0) {
                s->tms_counter[v] += sr;
                s->tms_output ^= (1u << v);
            }
            if (s->tms_output & (1u << v)) {
                sum += s->tms_vol[v];
            }
        }
    }
    return ((float)sum / (float)(32768 * 2)) * 2.0f - 0.5f;
}

static int update_c24(PhoenixAudioSave *s) {
    const int sr = PHOENIX_AUDIO_RATE;
    const double rc_dis = 20000.0 * 6.8e-6;
    const double rc_chg = (330.0 + 1000.0) * 6.8e-6;

    if (s->latch_a & 0x40u) {
        if (s->c24_level > 0) {
            s->c24_counter -= (int)((double)s->c24_level / rc_dis);
            if (s->c24_counter <= 0) {
                int n = -s->c24_counter / sr + 1;
                s->c24_counter += n * sr;
                s->c24_level -= n;
                if (s->c24_level < 0) s->c24_level = 0;
            }
        }
    } else {
        if (s->c24_level < TMS_VMAX) {
            s->c24_counter -= (int)((double)(TMS_VMAX - s->c24_level) / rc_chg);
            if (s->c24_counter <= 0) {
                int n = -s->c24_counter / sr + 1;
                s->c24_counter += n * sr;
                s->c24_level += n;
                if (s->c24_level > TMS_VMAX) s->c24_level = TMS_VMAX;
            }
        }
    }
    return TMS_VMAX - s->c24_level;
}

static int update_c25(PhoenixAudioSave *s) {
    const int sr = PHOENIX_AUDIO_RATE;
    const double rc_chg = (1000.0 + 330.0) * 6.8e-6;
    const double rc_dis = 47000.0 * 6.8e-6;

    if (s->latch_a & 0x80u) {
        if (s->c25_level < TMS_VMAX) {
            s->c25_counter -= (int)((double)(TMS_VMAX - s->c25_level) / rc_chg);
            if (s->c25_counter <= 0) {
                int n = -s->c25_counter / sr + 1;
                s->c25_counter += n * sr;
                s->c25_level += n;
                if (s->c25_level > TMS_VMAX) s->c25_level = TMS_VMAX;
            }
        }
    } else {
        if (s->c25_level > 0) {
            s->c25_counter -= (int)((double)s->c25_level / rc_dis);
            if (s->c25_counter <= 0) {
                int n = -s->c25_counter / sr + 1;
                s->c25_counter += n * sr;
                s->c25_level -= n;
                if (s->c25_level < 0) s->c25_level = 0;
            }
        }
    }
    return s->c25_level;
}

static float step_noise(PhoenixAudio *a) {
    PhoenixAudioSave *s = &a->st;
    const int sr = PHOENIX_AUDIO_RATE;
    int vc24 = update_c24(s);
    int vc25 = update_c25(s);
    int level = (vc24 < vc25) ? (vc24 + (vc25 - vc24) / 2) : (vc25 + (vc24 - vc25) / 2);
    int freq = 588 + (6325 * level) / 32768;

    s->noise_counter -= freq;
    if (s->noise_counter <= 0) {
        int n = (-s->noise_counter / sr) + 1;
        s->noise_counter += n * sr;
        s->noise_polyoffs = (s->noise_polyoffs + (uint32_t)n) & 0x3FFFFu;
        s->noise_polybit = (int)((a->poly18[s->noise_polyoffs >> 5] >> (s->noise_polyoffs & 31u)) & 1u);
    }

    int sum = 0;
    if (!s->noise_polybit) {
        sum += vc24;
    }

    s->noise_lp_counter -= 400;
    if (s->noise_lp_counter <= 0) {
        s->noise_lp_counter += sr;
        s->noise_lp_polybit = s->noise_polybit;
    }
    if (!s->noise_lp_polybit) {
        sum += vc25;
    }

    return (float)(sum / 2) / 32768.0f;
}

static float step_eff1(PhoenixAudioSave *s) {
    const float dt = 1.0f / (float)PHOENIX_AUDIO_RATE;
    int eff1_data = s->latch_b & 0x0Fu;
    int eff1_freq = (s->latch_b & 0x10u) != 0u;
    int eff1_filt = (s->latch_b & 0x20u) != 0u;

    /* RCDISC4 type 1 approximation (C7=6.8uF, R22=470, R23=100k, R24=33k) */
    float target_v = eff1_freq ? 1.05f : 4.40f;
    float tau      = eff1_freq ? 0.0032f : 0.17f;
    float alpha_cv = 1.0f - expf(-dt / tau);
    s->eff1_cv += alpha_cv * (target_v - s->eff1_cv);

    if (eff1_data >= 15) {
        return 0.0f;
    }

    float cv = s->eff1_cv;
    if (cv < 0.5f) cv = 0.5f;
    if (cv > 4.7f) cv = 4.7f;

    /* NE555 CV oscillator: R25=47k, R26=47k, C8=1nF, Vcc=5V */
    float t_hi = 94e-6f * logf((5.0f - 0.5f * cv) / (5.0f - cv));
    float t_lo = 47e-6f * 0.69314718f;
    float f555 = 1.0f / (t_hi + t_lo);
    float freq = f555 / (float)(2 * (16 - eff1_data));

    s->eff1_phase += (double)freq * (double)dt;
    s->eff1_phase -= floor(s->eff1_phase);
    float sq = (s->eff1_phase < 0.5) ? 1.0f : -1.0f;

    if (eff1_filt) {
        const float alpha_lp = 1.0f - expf(-2.0f * (float)M_PI * 372.0f * dt);
        s->eff1_lp += alpha_lp * (sq - s->eff1_lp);
        return s->eff1_lp * 0.909f;
    }
    s->eff1_lp = sq;
    return sq;
}

static float step_eff2(PhoenixAudioSave *s) {
    const float dt = 1.0f / (float)PHOENIX_AUDIO_RATE;
    int eff2_data = s->latch_a & 0x0Fu;
    int eff2_freq = (s->latch_a & 0x30u) >> 4;

    /* LFO1 (IC44): R40=47k, R41=100k, C = 0.01uF + optional 0.47uF / 1.0uF */
    double c_lfo1 = 0.01e-6 + ((eff2_freq & 1) ? 0.47e-6 : 0.0) + ((eff2_freq & 2) ? 1.0e-6 : 0.0);
    double f_lfo1 = 1.44 / (247000.0 * c_lfo1);
    s->lfo1_phase += f_lfo1 * (double)dt;
    s->lfo1_phase -= floor(s->lfo1_phase);
    float v_ic44 = (s->lfo1_phase < 0.59) ? 4.0f : 0.0f;

    /* LFO2 (IC51): R23=510k, R24=510k, C20=1uF (~0.941 Hz) */
    double f_lfo2 = 1.44 / (1530000.0 * 1.0e-6);
    s->lfo2_phase += f_lfo2 * (double)dt;
    s->lfo2_phase -= floor(s->lfo2_phase);
    float v_ic51 = (s->lfo2_phase < 0.67) ? 4.0f : 0.0f;

    /* Resistor mixers matching phoenix_a.cpp:274-311, 438-464 */
    float n35 = (v_ic44 * (1.0f / 10.0f) + v_ic51 * (1.0f / 10.2f) + 5.0f * (1.0f / 5.0f))
              / ((1.0f / 10.0f) + (1.0f / 10.2f) + (1.0f / 5.0f) + (1.0f / 10.0f));
    float n36 = (v_ic51 + n35) * 0.5f;

    /* C22 = 100 uF RC filter (tau ~ 0.305 s) */
    const float alpha_c22 = 1.0f - expf(-dt / 0.305f);
    s->c22_v += alpha_c22 * (n36 - s->c22_v);

    float cv = (v_ic44 * (1.0f / 10.0f) + s->c22_v * (1.0f / 5.1f) + 5.0f * (1.0f / 5.0f))
             / ((1.0f / 10.0f) + (1.0f / 5.1f) + (1.0f / 5.0f) + (1.0f / 10.0f));

    if (eff2_data >= 15) {
        return 0.0f;
    }

    if (cv < 0.3f) cv = 0.3f;
    if (cv > 4.8f) cv = 4.8f;

    /* IC50 NE555: R47=20k, R48=20k, C23=1nF, Vcc=5V */
    float t_hi = 40e-6f * logf((5.0f - 0.5f * cv) / (5.0f - cv));
    float t_lo = 20e-6f * 0.69314718f;
    float f555 = 1.0f / (t_hi + t_lo);
    float freq = f555 / (float)(2 * (16 - eff2_data));

    s->eff2_phase += (double)freq * (double)dt;
    s->eff2_phase -= floor(s->eff2_phase);
    float sq = (s->eff2_phase < 0.5) ? 1.0f : -1.0f;
    return (eff2_freq & 2) ? (sq * 0.5f) : sq;
}

static void emit_sample(PhoenixAudio *a) {
    float tms_out   = step_tms(a);
    float noise_out = step_noise(a);
    float eff1_out  = step_eff1(&a->st);
    float eff2_out  = step_eff2(&a->st);

    float mix = 0.40f * tms_out + 0.35f * noise_out + 0.28f * eff1_out + 0.28f * eff2_out;

    /* 1st-order DC-blocking high-pass filter */
    float y = mix - a->st.hp_prev_x + 0.997f * a->st.hp_prev_y;
    a->st.hp_prev_x = mix;
    a->st.hp_prev_y = y;

    float scaled = y * 26000.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < PHOENIX_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

void phoenix_audio_catchup_ctx(PhoenixAudio *a, uint64_t cpu_cycles) {
    if (!a || !a->enabled) {
        if (a) a->st.last_cpu_cycles = cpu_cycles;
        return;
    }
    if (cpu_cycles <= a->st.last_cpu_cycles) {
        return;
    }
    uint64_t dc = cpu_cycles - a->st.last_cpu_cycles;
    a->st.last_cpu_cycles = cpu_cycles;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double step  = PHOENIX_CYC_PER_SAMP * spd * ratio;

    a->st.cyc_accum += (double)dc;
    while (a->st.cyc_accum >= step) {
        a->st.cyc_accum -= step;
        emit_sample(a);
    }
}

void phoenix_audio_control_a_w(PhoenixAudio *a, uint64_t cpu_cycles, uint8_t val) {
    if (!a) return;
    phoenix_audio_catchup_ctx(a, cpu_cycles);
    a->st.latch_a = val;
    a->ctrl_a_writes++;
}

void phoenix_audio_control_b_w(PhoenixAudio *a, uint64_t cpu_cycles, uint8_t val) {
    if (!a) return;
    phoenix_audio_catchup_ctx(a, cpu_cycles);
    a->st.latch_b = val;
    a->ctrl_b_writes++;

    int tune = (val >> 6) & 3;
    if (tune != a->st.tms_tune_num) {
        a->st.tms_tune_num = tune;
        a->st.tms_tune_ofs = 0;
        a->st.tms_tune_max = 96;
        a->melody_changes++;
    }
}

void phoenix_audio_save(const PhoenixAudio *a, PhoenixAudioSave *out) {
    *out = a->st;
}

void phoenix_audio_restore(PhoenixAudio *a, const PhoenixAudioSave *in) {
    a->st = *in;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    phoenix_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int phoenix_audio_open_waveout(PhoenixAudio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = PHOENIX_AUDIO_RATE;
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
    for (int i = 0; i < PHOENIX_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(PHOENIX_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void phoenix_audio_close_waveout(PhoenixAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < PHOENIX_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void phoenix_audio_clear_buffers_ctx(PhoenixAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < PHOENIX_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void phoenix_audio_submit_ctx(PhoenixAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < PHOENIX_WAVEOUT_BUFS; i++) {
        if ((a->whdr[i].dwFlags & WHDR_DONE) == 0) {
            queued++;
        }
    }
    if (queued == 0) {
        const int pre_samples = 740;
        for (int p = 0; p < 2; p++) {
            WAVEHDR *hdr = &a->whdr[a->wpos];
            if ((hdr->dwFlags & WHDR_DONE) == 0) {
                break;
            }
            memset(a->wbuf[a->wpos], 0, (size_t)pre_samples * 2 * sizeof(int16_t));
            hdr->dwBufferLength = (DWORD)((size_t)pre_samples * 2 * sizeof(int16_t));
            hdr->dwFlags &= ~WHDR_DONE;
            waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
            a->wpos = (a->wpos + 1) % PHOENIX_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) {
            break;
        }
        int chunk = (remain > PHOENIX_WAVEOUT_SAMPLES) ? PHOENIX_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % PHOENIX_WAVEOUT_BUFS;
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
int  phoenix_audio_open_waveout(PhoenixAudio *a) { (void)a; return 0; }
void phoenix_audio_close_waveout(PhoenixAudio *a) { (void)a; }
void phoenix_audio_clear_buffers_ctx(PhoenixAudio *a) { a->pcm_count = 0; }
void phoenix_audio_submit_ctx(PhoenixAudio *a) { a->pcm_count = 0; }
#endif

/* Driver-level global wrappers */
int  phoenix_audio_open(void)            { return g_audio_ctx ? phoenix_audio_open_waveout(g_audio_ctx) : 0; }
void phoenix_audio_close(void)           { if (g_audio_ctx) phoenix_audio_close_waveout(g_audio_ctx); }
void phoenix_audio_set_muted(int muted)  { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  phoenix_audio_is_muted(void)        { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void phoenix_audio_clear_buffers(void)   { if (g_audio_ctx) phoenix_audio_clear_buffers_ctx(g_audio_ctx); }
void phoenix_audio_catchup(uint64_t cyc) { if (g_audio_ctx) phoenix_audio_catchup_ctx(g_audio_ctx, cyc); }
void phoenix_audio_submit(void)          { if (g_audio_ctx) phoenix_audio_submit_ctx(g_audio_ctx); }
void phoenix_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Rally-X clocks from MAME src/mame/namco/rallyx.cpp:200, 823, 857:
 *   MASTER_CLOCK = 18.432 MHz
 *   Z80          = MASTER_CLOCK / 6      = 3,072,000 Hz
 *   Namco WSG    = MASTER_CLOCK / 6 / 32 = 96,000 Hz (1 tick per 32 Z80 cycles)
 */
#define WSG_RATE_HZ        96000.0
#define WSG_TICKS_PER_OUT  (WSG_RATE_HZ / (double)RALLYX_AUDIO_RATE)

static RallyxAudio *g_audio_ctx = NULL;

void rallyx_audio_bind(RallyxAudio *a) {
    g_audio_ctx = a;
}

static int load_file_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open audio ROM: %s\n", path);
        return 0;
    }
    size_t got = fread(dst, 1, size, fp);
    fclose(fp);
    if (got != size) {
        fprintf(stderr, "[ERROR] Unexpected size in %s: %zu != %zu\n", path, got, size);
        return 0;
    }
    return 1;
}

static void bang_reset(RallyxBangState *b) {
    memset(b, 0, sizeof(*b));
    b->lfsr = 0x3FFFFu;
}

static float bang_step_sample(RallyxBangState *b) {
    const float dt = 1.0f / (float)RALLYX_AUDIO_RATE;
    const float discharge = expf(-dt / 0.172f); /* C35=1uF, R27+R31=172k */

    b->clk_accum += 2000.0 / (double)RALLYX_AUDIO_RATE; /* CLK4V = ~2 kHz */
    while (b->clk_accum >= 1.0) {
        b->clk_accum -= 1.0;
        uint32_t bit = ((b->lfsr >> 17) ^ (b->lfsr >> 12)) & 1u;
        b->lfsr = ((b->lfsr << 1) | bit) & 0x3FFFFu;
        if (b->lfsr == 0u) {
            b->lfsr = 1u;
        }
    }

    if (b->bang_line) {
        b->c35_v += (5.0f - b->c35_v) * 0.15f;
    } else if (b->lfsr & 1u) {
        b->c35_v *= discharge;
    }

    float noise_in = (b->lfsr & 1u) ? (b->c35_v * (22.0f / 172.0f)) : 0.0f;

    /* uA741 differentiator / high-pass (C5=10nF, R41=470k) */
    float hp = noise_in - b->bang_hp_x + 0.995f * b->bang_hp_y;
    b->bang_hp_x = noise_in;
    b->bang_hp_y = hp;

    /* Junction low-pass (C28=47nF) */
    b->bang_lp += 0.45f * (hp - b->bang_lp);
    return b->bang_lp;
}

int rallyx_audio_load_roms(RallyxAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_file_exact(rom_dir, "im5623.3p", a->wsg.wave_prom, 0x0100)) {
        return 0;
    }
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    rallyx_audio_reset(a, 0);
    return 1;
}

void rallyx_audio_reset(RallyxAudio *a, uint64_t z80_cycles) {
    namco_wsg_reset(&a->wsg);
    bang_reset(&a->bang);
    a->last_z80_cycles = z80_cycles;
    a->wsg_cyc_accum = 0.0;
    a->out_accum = 0.0;
    a->mix_sum = 0.0;
    a->mix_count = 0;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    a->samples_generated = 0;
    a->peak_sample = 0;
    rallyx_audio_clear_buffers_ctx(a);
}

static void emit_sample(RallyxAudio *a, double wsg_val) {
    float bang_val = bang_step_sample(&a->bang);
    double scaled = wsg_val * 65.0 + (double)bang_val * 18000.0;
    if (scaled > 32767.0)  scaled = 32767.0;
    if (scaled < -32768.0) scaled = -32768.0;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < RALLYX_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

void rallyx_audio_catchup_ctx(RallyxAudio *a, uint64_t z80_cycles) {
    if (!a || !a->enabled) {
        if (a) a->last_z80_cycles = z80_cycles;
        return;
    }
    if (z80_cycles <= a->last_z80_cycles) {
        return;
    }

    uint64_t dz = z80_cycles - a->last_z80_cycles;
    a->last_z80_cycles = z80_cycles;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double step_out = WSG_TICKS_PER_OUT * spd * ratio;

    a->wsg_cyc_accum += (double)dz;
    while (a->wsg_cyc_accum >= 32.0) {
        a->wsg_cyc_accum -= 32.0;
        int samp = namco_wsg_tick_96k(&a->wsg);
        a->mix_sum += (double)samp;
        a->mix_count++;
        a->out_accum += 1.0;

        if (a->out_accum >= step_out) {
            a->out_accum -= step_out;
            double avg = (a->mix_count > 0) ? (a->mix_sum / (double)a->mix_count) : 0.0;
            a->mix_sum = 0.0;
            a->mix_count = 0;
            emit_sample(a, avg);
        }
    }
}

void rallyx_audio_wsg_w(RallyxAudio *a, uint64_t z80_cycles, uint8_t offset, uint8_t data) {
    if (!a) return;
    rallyx_audio_catchup_ctx(a, z80_cycles);
    namco_wsg_write(&a->wsg, offset, data);
}

void rallyx_audio_bang_w(RallyxAudio *a, uint64_t z80_cycles, int state) {
    if (!a) return;
    rallyx_audio_catchup_ctx(a, z80_cycles);
    uint8_t next = state ? 1u : 0u;
    if (!a->bang.bang_line && next) {
        a->bang.bang_triggers++;
    }
    a->bang.bang_line = next;
}

void rallyx_audio_save(const RallyxAudio *a, RallyxAudioSave *out) {
    out->wsg_state       = a->wsg.st;
    out->bang_state      = a->bang;
    out->last_z80_cycles = a->last_z80_cycles;
    out->wsg_cyc_accum   = a->wsg_cyc_accum;
    out->out_accum       = a->out_accum;
    out->mix_sum         = a->mix_sum;
    out->mix_count       = a->mix_count;
}

void rallyx_audio_restore(RallyxAudio *a, const RallyxAudioSave *in) {
    a->wsg.st          = in->wsg_state;
    a->bang            = in->bang_state;
    a->last_z80_cycles = in->last_z80_cycles;
    a->wsg_cyc_accum   = in->wsg_cyc_accum;
    a->out_accum       = in->out_accum;
    a->mix_sum         = in->mix_sum;
    a->mix_count       = in->mix_count;
    a->pcm_count       = 0;
    a->drc_ratio       = 1.0;
    rallyx_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int rallyx_audio_open_waveout(RallyxAudio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = RALLYX_AUDIO_RATE;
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
    for (int i = 0; i < RALLYX_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(RALLYX_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void rallyx_audio_close_waveout(RallyxAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < RALLYX_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void rallyx_audio_clear_buffers_ctx(RallyxAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < RALLYX_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void rallyx_audio_submit_ctx(RallyxAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < RALLYX_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % RALLYX_WAVEOUT_BUFS;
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
        int chunk = (remain > RALLYX_WAVEOUT_SAMPLES) ? RALLYX_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % RALLYX_WAVEOUT_BUFS;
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
int  rallyx_audio_open_waveout(RallyxAudio *a) { (void)a; return 0; }
void rallyx_audio_close_waveout(RallyxAudio *a) { (void)a; }
void rallyx_audio_clear_buffers_ctx(RallyxAudio *a) { a->pcm_count = 0; }
void rallyx_audio_submit_ctx(RallyxAudio *a) { a->pcm_count = 0; }
#endif

/* Driver-level global wrappers */
int  rallyx_audio_open(void)            { return g_audio_ctx ? rallyx_audio_open_waveout(g_audio_ctx) : 0; }
void rallyx_audio_close(void)           { if (g_audio_ctx) rallyx_audio_close_waveout(g_audio_ctx); }
void rallyx_audio_set_muted(int muted)  { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  rallyx_audio_is_muted(void)        { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void rallyx_audio_clear_buffers(void)   { if (g_audio_ctx) rallyx_audio_clear_buffers_ctx(g_audio_ctx); }
void rallyx_audio_catchup(uint64_t cyc) { if (g_audio_ctx) rallyx_audio_catchup_ctx(g_audio_ctx, cyc); }
void rallyx_audio_submit(void)          { if (g_audio_ctx) rallyx_audio_submit_ctx(g_audio_ctx); }
void rallyx_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

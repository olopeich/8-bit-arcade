#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Exact Namco System 1 clocks from MAME src/mame/namco/namcos1.cpp:
 *   MC6809E clock = 49.152 MHz / 32 = 1.536000 MHz
 *   YM2151  clock = 3.579545 MHz (stereo, 0.50 / 0.50)
 *   CUS30   clock = 49.152 MHz / 2048 / 2 = 12,000 Hz (192 kHz internal, stereo, 0.50 / 0.50)
 *   Dual 8-bit R-2R DACs mixed before active 2-pole LPF (fc = 3.3 kHz, -12 dB/oct)
 */
#define SPLATTER_CPU_CLOCK_HZ  1536000.0
#define SPLATTER_YM_CLOCK_HZ   3579545.0
#define SPLATTER_CYC_PER_SAMP  (SPLATTER_CPU_CLOCK_HZ / (double)SPLATTER_AUDIO_RATE)
#define SPLATTER_DAC_LPF_HZ    3300.0

static void init_dac_lpf(SplatterAudio *a) {
    double k = tan(M_PI * SPLATTER_DAC_LPF_HZ / (double)SPLATTER_AUDIO_RATE);
    double k2 = k * k;
    double norm = 1.0 / (1.0 + sqrt(2.0) * k + k2);
    a->lpf_b0 = (float)(k2 * norm);
    a->lpf_b1 = (float)(2.0 * k2 * norm);
    a->lpf_b2 = (float)(k2 * norm);
    a->lpf_a1 = (float)(2.0 * (k2 - 1.0) * norm);
    a->lpf_a2 = (float)((1.0 - sqrt(2.0) * k + k2) * norm);
}

static inline void sync_ym_firq(SplatterAudio *a) {
    if (!a->audiocpu) {
        return;
    }
    uint8_t active = ym2151_irq_active(&a->ym) ? 1u : 0u;
    if (active && !a->prev_firq) {
        a->ym_firqs++;
    }
    a->prev_firq = active;
    m6809_set_firq(a->audiocpu, (int)active);
}

static int16_t clamp_pcm(float x) {
    float scaled = x * 32768.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    return (int16_t)scaled;
}

static void emit_sample(SplatterAudio *a, float in_l, float in_r) {
    /* 1st-order DC-blocking HPF (~20 Hz at 44.1 kHz) per channel */
    float yl = in_l - a->hp_x_l + 0.997f * a->hp_y_l;
    a->hp_x_l = in_l;
    a->hp_y_l = yl;

    float yr = in_r - a->hp_x_r + 0.997f * a->hp_y_r;
    a->hp_x_r = in_r;
    a->hp_y_r = yr;

    int16_t sl = clamp_pcm(yl);
    int16_t sr = clamp_pcm(yr);

    int16_t ml = (sl < 0) ? (int16_t)(-(int)sl) : sl;
    int16_t mr = (sr < 0) ? (int16_t)(-(int)sr) : sr;
    int16_t mag = (ml > mr) ? ml : mr;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < SPLATTER_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = sl;
        a->pcm_buf[idx + 1] = sr;
        a->pcm_count++;
    }
}

void splatter_audio_init(SplatterAudio *a) {
    memset(a, 0, sizeof(*a));
    ym2151_init_tables();
    init_dac_lpf(a);
    a->speed_ratio = 1.0;
    a->drc_ratio   = 1.0;
    splatter_audio_reset(a);
}

void splatter_audio_attach_cpu(SplatterAudio *a, M6809CPU *audiocpu) {
    a->audiocpu = audiocpu;
    a->prev_firq = ym2151_irq_active(&a->ym) ? 1u : 0u;
}

void splatter_audio_reset(SplatterAudio *a) {
    int muted = a->muted;
    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    M6809CPU *audiocpu = a->audiocpu;
#ifdef _WIN32
    HWAVEOUT hwo = a->hwo;
    int waveout_open = a->waveout_open;
    WAVEHDR whdr[SPLATTER_WAVEOUT_BUFS];
    int16_t wbuf[SPLATTER_WAVEOUT_BUFS][SPLATTER_WAVEOUT_SAMPLES * 2];
    int wpos = a->wpos;
    if (waveout_open) {
        memcpy(whdr, a->whdr, sizeof(whdr));
        memcpy(wbuf, a->wbuf, sizeof(wbuf));
    }
#endif

    memset(a, 0, sizeof(*a));
    ym2151_init_tables();
    ym2151_reset(&a->ym);
    cus30_reset(&a->cus30);
    init_dac_lpf(a);

    a->dac[0]      = 0x80u;
    a->dac[1]      = 0x80u;
    a->dac_gain[0] = 0u;
    a->dac_gain[1] = 0u;
    a->speed_ratio = spd;
    a->drc_ratio   = 1.0;
    a->muted       = muted;
    a->audiocpu    = audiocpu;

#ifdef _WIN32
    if (waveout_open) {
        a->hwo = hwo;
        a->waveout_open = waveout_open;
        memcpy(a->whdr, whdr, sizeof(whdr));
        memcpy(a->wbuf, wbuf, sizeof(wbuf));
        a->wpos = wpos;
    }
#endif
    splatter_audio_clear_buffers(a);
}

void splatter_audio_shutdown(SplatterAudio *a) {
    splatter_audio_close_waveout(a);
}

void splatter_audio_set_muted(SplatterAudio *a, int muted) {
    a->muted = muted ? 1 : 0;
}

void splatter_audio_set_speed(SplatterAudio *a, double speed_ratio) {
    if (speed_ratio < 0.85) speed_ratio = 0.85;
    if (speed_ratio > 1.15) speed_ratio = 1.15;
    a->speed_ratio = speed_ratio;
}

void splatter_audio_catchup(SplatterAudio *a, uint64_t cpu_cycles) {
    if (cpu_cycles <= a->last_cpu_cyc) {
        return;
    }
    uint64_t dcyc = cpu_cycles - a->last_cpu_cyc;
    a->last_cpu_cyc = cpu_cycles;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = SPLATTER_CYC_PER_SAMP * spd * ratio;
    double eff_out_rate = (double)SPLATTER_AUDIO_RATE / (spd * ratio);

    a->sample_accum += (double)dcyc;
    while (a->sample_accum >= cyc_per_samp) {
        a->sample_accum -= cyc_per_samp;

        float ym_l = 0.0f, ym_r = 0.0f;
        ym2151_render_stereo(&a->ym, SPLATTER_YM_CLOCK_HZ, eff_out_rate, &ym_l, &ym_r);
        sync_ym_firq(a);

        float cus_l = 0.0f, cus_r = 0.0f;
        cus30_render_stereo(&a->cus30, eff_out_rate, &cus_l, &cus_r);

        float g0 = (float)(a->dac_gain[0] + 1u) * 0.25f;
        float g1 = (float)(a->dac_gain[1] + 1u) * 0.25f;
        float d0 = (((float)a->dac[0] - 128.0f) / 128.0f) * g0;
        float d1 = (((float)a->dac[1] - 128.0f) / 128.0f) * g1;
        float dac_in = 0.5f * (d0 + d1);

        /* 2-pole Butterworth 3.3 kHz LPF (Transposed Direct Form II) */
        float dac_out = a->lpf_b0 * dac_in + a->dac_z1;
        a->dac_z1 = a->lpf_b1 * dac_in - a->lpf_a1 * dac_out + a->dac_z2;
        a->dac_z2 = a->lpf_b2 * dac_in - a->lpf_a2 * dac_out;

        float mix_l = (ym_l + cus_l + dac_out) * 0.85f;
        float mix_r = (ym_r + cus_r + dac_out) * 0.85f;
        emit_sample(a, mix_l, mix_r);
    }
}

uint8_t splatter_audio_ym_r(SplatterAudio *a, uint64_t cyc, uint16_t addr) {
    splatter_audio_catchup(a, cyc);
    return ym2151_read(&a->ym, (uint8_t)(addr & 1u));
}

void splatter_audio_ym_w(SplatterAudio *a, uint64_t cyc, uint16_t addr, uint8_t val) {
    splatter_audio_catchup(a, cyc);
    ym2151_write(&a->ym, (uint8_t)(addr & 1u), val);
    sync_ym_firq(a);
}

uint8_t splatter_audio_cus30_r(SplatterAudio *a, uint64_t cyc, uint16_t off) {
    off &= 0x3FFu;
    if (off >= 0x100u && off < 0x140u && ((off & 7u) == 5u)) {
        splatter_audio_catchup(a, cyc);
    }
    return cus30_read(&a->cus30, off);
}

void splatter_audio_cus30_w(SplatterAudio *a, uint64_t cyc, uint16_t off, uint8_t val) {
    off &= 0x3FFu;
    if (off < 0x140u) {
        splatter_audio_catchup(a, cyc);
    }
    cus30_write(&a->cus30, off, val);
}

void splatter_audio_dac_w(SplatterAudio *a, uint64_t cyc, int ch, uint8_t val) {
    if (ch != 0 && ch != 1) {
        return;
    }
    splatter_audio_catchup(a, cyc);
    a->dac[ch] = val;
    a->dac_writes++;
}

void splatter_audio_dac_gain_w(SplatterAudio *a, uint64_t cyc, uint8_t val) {
    splatter_audio_catchup(a, cyc);
    a->dac_gain[0] = (uint8_t)((((val >> 2) & 1u) << 1) | (val & 1u));
    a->dac_gain[1] = (uint8_t)((((val >> 4) & 1u) << 1) | ((val >> 3) & 1u));
}

void splatter_audio_get_save(const SplatterAudio *a, SplatterAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->ym           = a->ym;
    out->cus30        = a->cus30;
    out->dac[0]       = a->dac[0];
    out->dac[1]       = a->dac[1];
    out->dac_gain[0]  = a->dac_gain[0];
    out->dac_gain[1]  = a->dac_gain[1];
    out->dac_z1       = a->dac_z1;
    out->dac_z2       = a->dac_z2;
    out->hp_x_l       = a->hp_x_l;
    out->hp_y_l       = a->hp_y_l;
    out->hp_x_r       = a->hp_x_r;
    out->hp_y_r       = a->hp_y_r;
    out->last_cpu_cyc = a->last_cpu_cyc;
    out->sample_accum = a->sample_accum;
}

void splatter_audio_set_save(SplatterAudio *a, const SplatterAudioSave *in) {
    a->ym           = in->ym;
    a->cus30        = in->cus30;
    a->dac[0]       = in->dac[0];
    a->dac[1]       = in->dac[1];
    a->dac_gain[0]  = in->dac_gain[0];
    a->dac_gain[1]  = in->dac_gain[1];
    a->dac_z1       = in->dac_z1;
    a->dac_z2       = in->dac_z2;
    a->hp_x_l       = in->hp_x_l;
    a->hp_y_l       = in->hp_y_l;
    a->hp_x_r       = in->hp_x_r;
    a->hp_y_r       = in->hp_y_r;
    a->last_cpu_cyc = in->last_cpu_cyc;
    a->sample_accum = in->sample_accum;
    a->prev_firq    = ym2151_irq_active(&a->ym) ? 1u : 0u;
    a->pcm_count    = 0;
    a->drc_ratio    = 1.0;
    splatter_audio_clear_buffers(a);
}

#ifdef _WIN32
int splatter_audio_open_waveout(SplatterAudio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = SPLATTER_AUDIO_RATE;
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
    for (int i = 0; i < SPLATTER_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(SPLATTER_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void splatter_audio_close_waveout(SplatterAudio *a) {
    if (!a->waveout_open) {
        return;
    }
    waveOutReset(a->hwo);
    for (int i = 0; i < SPLATTER_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void splatter_audio_clear_buffers(SplatterAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < SPLATTER_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void splatter_audio_submit(SplatterAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < SPLATTER_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % SPLATTER_WAVEOUT_BUFS;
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
        int chunk = (remain > SPLATTER_WAVEOUT_SAMPLES) ? SPLATTER_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % SPLATTER_WAVEOUT_BUFS;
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
int  splatter_audio_open_waveout(SplatterAudio *a) { (void)a; return 0; }
void splatter_audio_close_waveout(SplatterAudio *a) { (void)a; }
void splatter_audio_clear_buffers(SplatterAudio *a) { a->pcm_count = 0; }
void splatter_audio_submit(SplatterAudio *a) { a->pcm_count = 0; }
#endif

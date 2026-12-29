#include "audio.h"

#include <stdio.h>
#include <string.h>

/* Clean-room Shao-lin's Road dual SN76489A audio synthesizer (BSD-3-Clause).
 * MC6809E clock = 18.432 MHz / 12 = 1.536 MHz.
 *   sn1 = 1.536 MHz (/16 internal = 96 kHz -> 1 tick per 16 MC6809 cycles)
 *   sn2 = 3.072 MHz (/16 internal = 192 kHz -> 1 tick per 8 MC6809 cycles)
 */
#define SHAOLINS_MAIN_CLOCK_HZ   1536000.0
#define SHAOLINS_CYC_PER_SAMPLE  (SHAOLINS_MAIN_CLOCK_HZ / (double)SHAOLINS_AUDIO_RATE)

static ShaolinsAudio *g_audio_ctx = NULL;

void shaolins_audio_bind(ShaolinsAudio *a) {
    g_audio_ctx = a;
}

void shaolins_audio_reset(ShaolinsAudio *a) {
    sn76489_init(&a->sn1);
    sn76489_init(&a->sn2);
    a->last_main_cyc     = 0u;
    a->sn1_rem           = 0u;
    a->sn2_rem           = 0u;
    a->sample_accum      = 0.0;
    a->sn1_last          = 0;
    a->sn2_last          = 0;
    a->hp_prev_x         = 0.0f;
    a->hp_prev_y         = 0.0f;
    a->enabled           = 1;
    a->speed_ratio       = 1.0;
    a->pcm_count         = 0;
    a->drc_ratio         = 1.0;
    a->samples_generated = 0u;
    a->peak_sample       = 0;
    shaolins_audio_clear_buffers_ctx(a);
}

static void emit_sample(ShaolinsAudio *a) {
    float raw = ((float)a->sn1_last + (float)a->sn2_last) * 0.55f;
    float y = raw - a->hp_prev_x + 0.997f * a->hp_prev_y;
    a->hp_prev_x = raw;
    a->hp_prev_y = y;

    if (y > 32767.0f)  y = 32767.0f;
    if (y < -32768.0f) y = -32768.0f;
    int16_t s = (int16_t)y;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < SHAOLINS_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

void shaolins_audio_catchup_ctx(ShaolinsAudio *a, uint64_t main_cyc) {
    if (!a || !a->enabled || main_cyc <= a->last_main_cyc) {
        return;
    }
    uint64_t dc = main_cyc - a->last_main_cyc;
    a->last_main_cyc = main_cyc;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = SHAOLINS_CYC_PER_SAMPLE * spd * ratio;

    for (uint64_t i = 0; i < dc; i++) {
        a->sn1_rem++;
        if (a->sn1_rem >= 16u) {
            a->sn1_rem -= 16u;
            a->sn1_last = sn76489_step(&a->sn1);
        }
        a->sn2_rem++;
        if (a->sn2_rem >= 8u) {
            a->sn2_rem -= 8u;
            a->sn2_last = sn76489_step(&a->sn2);
        }
        a->sample_accum += 1.0;
        if (a->sample_accum >= cyc_per_samp) {
            a->sample_accum -= cyc_per_samp;
            emit_sample(a);
        }
    }
}

void shaolins_audio_sn1_w(ShaolinsAudio *a, uint64_t main_cyc, uint8_t val) {
    if (!a) return;
    shaolins_audio_catchup_ctx(a, main_cyc);
    sn76489_write(&a->sn1, val);
}

void shaolins_audio_sn2_w(ShaolinsAudio *a, uint64_t main_cyc, uint8_t val) {
    if (!a) return;
    shaolins_audio_catchup_ctx(a, main_cyc);
    sn76489_write(&a->sn2, val);
}

void shaolins_audio_save(const ShaolinsAudio *a, ShaolinsAudioSave *out) {
    out->sn1           = a->sn1.st;
    out->sn2           = a->sn2.st;
    out->last_main_cyc = a->last_main_cyc;
    out->sn1_rem       = a->sn1_rem;
    out->sn2_rem       = a->sn2_rem;
    out->sample_accum  = a->sample_accum;
    out->hp_prev_x     = a->hp_prev_x;
    out->hp_prev_y     = a->hp_prev_y;
}

void shaolins_audio_restore(ShaolinsAudio *a, const ShaolinsAudioSave *in) {
    sn76489_init(&a->sn1);
    sn76489_init(&a->sn2);
    a->sn1.st        = in->sn1;
    a->sn2.st        = in->sn2;
    a->last_main_cyc = in->last_main_cyc;
    a->sn1_rem       = in->sn1_rem;
    a->sn2_rem       = in->sn2_rem;
    a->sample_accum  = in->sample_accum;
    a->hp_prev_x     = in->hp_prev_x;
    a->hp_prev_y     = in->hp_prev_y;
    a->pcm_count     = 0;
    a->drc_ratio     = 1.0;
    shaolins_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int shaolins_audio_open_waveout(ShaolinsAudio *a) {
    if (a->waveout_open) return 1;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = SHAOLINS_AUDIO_RATE;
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
    for (int i = 0; i < SHAOLINS_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(SHAOLINS_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void shaolins_audio_close_waveout(ShaolinsAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < SHAOLINS_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void shaolins_audio_clear_buffers_ctx(ShaolinsAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < SHAOLINS_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void shaolins_audio_submit_ctx(ShaolinsAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < SHAOLINS_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % SHAOLINS_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > SHAOLINS_WAVEOUT_SAMPLES) ? SHAOLINS_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % SHAOLINS_WAVEOUT_BUFS;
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
int  shaolins_audio_open_waveout(ShaolinsAudio *a) { (void)a; return 0; }
void shaolins_audio_close_waveout(ShaolinsAudio *a) { (void)a; }
void shaolins_audio_clear_buffers_ctx(ShaolinsAudio *a) { a->pcm_count = 0; }
void shaolins_audio_submit_ctx(ShaolinsAudio *a) { a->pcm_count = 0; }
#endif

int  shaolins_audio_open(void)            { return g_audio_ctx ? shaolins_audio_open_waveout(g_audio_ctx) : 0; }
void shaolins_audio_close(void)           { if (g_audio_ctx) shaolins_audio_close_waveout(g_audio_ctx); }
void shaolins_audio_set_muted(int muted)  { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  shaolins_audio_is_muted(void)        { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void shaolins_audio_clear_buffers(void)   { if (g_audio_ctx) shaolins_audio_clear_buffers_ctx(g_audio_ctx); }
void shaolins_audio_catchup(uint64_t cyc) { if (g_audio_ctx) shaolins_audio_catchup_ctx(g_audio_ctx, cyc); }
void shaolins_audio_submit(void)          { if (g_audio_ctx) shaolins_audio_submit_ctx(g_audio_ctx); }
void shaolins_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Exact Popeye (TPP2) clocks from MAME popeye.cpp:542-562:
 *   Main Z80   = 8.0 MHz / 2 = 4,000,000 Hz
 *   AY-3-8910A = 8.0 MHz / 4 = 2,000,000 Hz
 */
#define POPEYE_MAIN_CLOCK_HZ   4000000.0
#define POPEYE_AY_CLOCK_HZ     2000000u
#define POPEYE_MAIN_PER_SAMPLE (POPEYE_MAIN_CLOCK_HZ / (double)POPEYE_AUDIO_RATE)

/* RC filter constants derived from mamedev/src/mame/nintendo/nl_popeye.cpp:
 *   Ch A: R_ay(1k) || R52(2k) + R53(2k) = ~2.67k feeding C4(47nF) -> fc ~1270 Hz
 *   Summing weights: R51=20k (Ch A), R57=30k (Ch B), R60=30k (Ch C) -> 1.5 : 1.0 : 1.0
 *   Summing node LPF: C40=680pF into R_eq~8.57k -> fc ~27 kHz (clamped safely below Nyquist)
 *   DC blocker HPF: C7=3.3uF -> ~15 Hz
 */
#define POPEYE_CHA_ALPHA   0.153f   /* 1 - exp(-2*pi*1270 / 48000) */
#define POPEYE_SUM_ALPHA   0.850f   /* gentle anti-alias at top of audio band */
#define POPEYE_HP_R        0.998f   /* ~15 Hz DC blocker at 48 kHz */
#define POPEYE_OUT_GAIN    1.15f    /* ~77% peak, 0.00% clipping, matches MAME loudness */

static PopeyeAudio *g_audio_ctx = NULL;

void popeye_audio_bind(PopeyeAudio *a) {
    g_audio_ctx = a;
}

void popeye_audio_init(PopeyeAudio *a) {
    memset(a, 0, sizeof(*a));
    a->speed_ratio = 1.0;
    a->drc_ratio = 1.0;
    ay8910_init(&a->ay, POPEYE_AY_CLOCK_HZ);
    a->next_sample_cyc = POPEYE_MAIN_PER_SAMPLE;
}

void popeye_audio_reset(PopeyeAudio *a) {
    AyPortReadCb  ra = a->ay.port_a_r;
    AyPortWriteCb pb = a->ay.port_b_w;
    void *u = a->ay.user;
    ay8910_reset(&a->ay);
    a->ay.port_a_r = ra;
    a->ay.port_b_w = pb;
    a->ay.user = u;
    a->last_main_cycles = 0u;
    a->next_sample_cyc = POPEYE_MAIN_PER_SAMPLE;
    a->drc_ratio = 1.0;
    a->cha_lpf = 0.0f;
    a->sum_lpf = 0.0f;
    a->hp_prev_x = 0.0f;
    a->hp_prev_y = 0.0f;
    a->pcm_count = 0;
    a->ay_addr_wr = 0u;
    a->ay_data_wr = 0u;
    a->ay_data_rd = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;
    popeye_audio_clear_buffers();
}

void popeye_audio_attach_ports(PopeyeAudio *a,
                               AyPortReadCb port_a_r,
                               AyPortWriteCb port_b_w,
                               void *user) {
    a->ay.port_a_r = port_a_r;
    a->ay.port_b_w = port_b_w;
    a->ay.user = user;
}

static void emit_sample(PopeyeAudio *a) {
    float ch[3] = { 0.0f, 0.0f, 0.0f };
    ay8910_sample_channels(&a->ay, (double)POPEYE_AUDIO_RATE, ch);

    /* Channel A passive RC low-pass (R53/C4) */
    a->cha_lpf += POPEYE_CHA_ALPHA * (ch[0] - a->cha_lpf);

    /* Weighted summing node (1/20k : 1/30k : 1/30k = 1.5 : 1.0 : 1.0, normalized by 3.5) */
    float mixed = (1.5f * a->cha_lpf + ch[1] + ch[2]) * (1.0f / 3.5f);

    /* Summing-node gentle LPF (C40) */
    a->sum_lpf += POPEYE_SUM_ALPHA * (mixed - a->sum_lpf);

    /* DC-blocking HPF (C7) */
    float hp = a->sum_lpf - a->hp_prev_x + POPEYE_HP_R * a->hp_prev_y;
    a->hp_prev_x = a->sum_lpf;
    a->hp_prev_y = hp;

    float scaled = hp * POPEYE_OUT_GAIN * 32768.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < POPEYE_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

void popeye_audio_catchup_ctx(PopeyeAudio *a, uint64_t main_cycles) {
    if (main_cycles < a->last_main_cycles) {
        a->last_main_cycles = main_cycles;
        a->next_sample_cyc = (double)main_cycles + POPEYE_MAIN_PER_SAMPLE;
        return;
    }
    double step = POPEYE_MAIN_PER_SAMPLE * a->speed_ratio * a->drc_ratio;
    if (step < POPEYE_MAIN_PER_SAMPLE * 0.8) step = POPEYE_MAIN_PER_SAMPLE * 0.8;
    if (step > POPEYE_MAIN_PER_SAMPLE * 1.2) step = POPEYE_MAIN_PER_SAMPLE * 1.2;

    while (a->next_sample_cyc <= (double)main_cycles) {
        emit_sample(a);
        a->next_sample_cyc += step;
    }
    a->last_main_cycles = main_cycles;
}

void popeye_audio_write_addr(PopeyeAudio *a, uint64_t main_cycles, uint8_t addr) {
    popeye_audio_catchup_ctx(a, main_cycles);
    ay8910_write_addr(&a->ay, addr);
    a->ay_addr_wr++;
}

void popeye_audio_write_data(PopeyeAudio *a, uint64_t main_cycles, uint8_t data) {
    popeye_audio_catchup_ctx(a, main_cycles);
    ay8910_write_data(&a->ay, data);
    a->ay_data_wr++;
}

uint8_t popeye_audio_read_ay(PopeyeAudio *a, uint64_t main_cycles) {
    popeye_audio_catchup_ctx(a, main_cycles);
    a->ay_data_rd++;
    return ay8910_read_data(&a->ay);
}

void popeye_audio_save(const PopeyeAudio *a, PopeyeAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->ay = a->ay;
    out->ay.port_a_r = NULL;
    out->ay.port_b_r = NULL;
    out->ay.port_a_w = NULL;
    out->ay.port_b_w = NULL;
    out->ay.user = NULL;
    out->last_main_cycles = a->last_main_cycles;
    out->next_sample_cyc = a->next_sample_cyc;
    out->cha_lpf = a->cha_lpf;
    out->sum_lpf = a->sum_lpf;
    out->hp_prev_x = a->hp_prev_x;
    out->hp_prev_y = a->hp_prev_y;
}

void popeye_audio_restore(PopeyeAudio *a, const PopeyeAudioSave *in,
                          AyPortReadCb port_a_r, AyPortWriteCb port_b_w, void *user) {
    a->ay = in->ay;
    a->ay.port_a_r = port_a_r;
    a->ay.port_b_r = NULL;
    a->ay.port_a_w = NULL;
    a->ay.port_b_w = port_b_w;
    a->ay.user = user;
    a->last_main_cycles = in->last_main_cycles;
    a->next_sample_cyc = in->next_sample_cyc;
    a->cha_lpf = in->cha_lpf;
    a->sum_lpf = in->sum_lpf;
    a->hp_prev_x = in->hp_prev_x;
    a->hp_prev_y = in->hp_prev_y;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    popeye_audio_clear_buffers();
}

#ifdef _WIN32
static void clear_waveout(PopeyeAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < POPEYE_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

int popeye_audio_open(void) {
    PopeyeAudio *a = g_audio_ctx;
    if (!a || a->waveout_open) return a ? 1 : 0;

    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = POPEYE_AUDIO_RATE;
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
    for (int i = 0; i < POPEYE_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(POPEYE_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void popeye_audio_close(void) {
    PopeyeAudio *a = g_audio_ctx;
    if (!a || !a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < POPEYE_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void popeye_audio_clear_buffers(void) {
    if (g_audio_ctx) clear_waveout(g_audio_ctx);
}

void popeye_audio_submit(void) {
    PopeyeAudio *a = g_audio_ctx;
    if (!a || !a->waveout_open || a->muted || a->pcm_count <= 0) {
        if (a) a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < POPEYE_WAVEOUT_BUFS; i++) {
        if ((a->whdr[i].dwFlags & WHDR_DONE) == 0) queued++;
    }
    if (queued == 0) {
        const int pre_samples = 800;
        for (int p = 0; p < 2; p++) {
            WAVEHDR *hdr = &a->whdr[a->wpos];
            if ((hdr->dwFlags & WHDR_DONE) == 0) break;
            memset(a->wbuf[a->wpos], 0, (size_t)pre_samples * 2 * sizeof(int16_t));
            hdr->dwBufferLength = (DWORD)((size_t)pre_samples * 2 * sizeof(int16_t));
            hdr->dwFlags &= ~WHDR_DONE;
            waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
            a->wpos = (a->wpos + 1) % POPEYE_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > POPEYE_WAVEOUT_SAMPLES) ? POPEYE_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % POPEYE_WAVEOUT_BUFS;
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
int  popeye_audio_open(void)          { return 0; }
void popeye_audio_close(void)         {}
void popeye_audio_clear_buffers(void) { if (g_audio_ctx) g_audio_ctx->pcm_count = 0; }
void popeye_audio_submit(void)        { if (g_audio_ctx) g_audio_ctx->pcm_count = 0; }
#endif

void popeye_audio_set_muted(int muted) {
    if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0;
}

int popeye_audio_is_muted(void) {
    return g_audio_ctx ? g_audio_ctx->muted : 1;
}

void popeye_audio_catchup(uint64_t main_cycles) {
    if (g_audio_ctx) popeye_audio_catchup_ctx(g_audio_ctx, main_cycles);
}

void popeye_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void dorunrun_audio_init(DorunrunAudio *a) {
    memset(a, 0, sizeof(*a));
    for (int i = 0; i < 4; i++) {
        sn76489_init(&a->sn[i]);
    }
    a->dc_r = exp(-2.0 * M_PI * 15.0 / (double)DORUNRUN_AUDIO_RATE);
    a->speed_ratio = 1.0;
}

void dorunrun_audio_reset(DorunrunAudio *a, uint64_t sub_cycles) {
    for (int i = 0; i < 4; i++) {
        sn76489_reset(&a->sn[i]);
        a->sn_writes[i] = 0;
    }
    a->last_sub_cyc = sub_cycles;
    a->tick_accum = 0.0;
    a->sample_accum = 0.0;
    a->sample_sum = 0.0;
    a->sample_cnt = 0u;
    a->dc_x1 = 0.0;
    a->dc_y1 = 0.0;
    a->dc_r = exp(-2.0 * M_PI * 15.0 / (double)DORUNRUN_AUDIO_RATE);
    a->peak_sample = 0;
    a->ring_rd = 0;
    a->ring_wr = 0;
}

static void emit_sample(DorunrunAudio *a) {
    double raw = (a->sample_cnt > 0u) ? (a->sample_sum / (double)a->sample_cnt) : 0.0;
    a->sample_sum = 0.0;
    a->sample_cnt = 0u;

    /* Scale 4 equal SN76489A chips smoothly (each peaks around +/- 32767) */
    double norm = raw / 32768.0;
    double y = norm - a->dc_x1 + a->dc_r * a->dc_y1;
    a->dc_x1 = norm;
    a->dc_y1 = y;

    int32_t s = (int32_t)(y * 28000.0);
    if (s > 32767)  s = 32767;
    if (s < -32768) s = -32768;

    int32_t abs_s = (s < 0) ? -s : s;
    if (abs_s > a->peak_sample) {
        a->peak_sample = (int16_t)abs_s;
    }

    uint32_t next_wr = (a->ring_wr + 1u) & (DORUNRUN_RING_SAMPLES - 1u);
    if (next_wr != a->ring_rd) {
        a->ring[a->ring_wr] = (int16_t)s;
        a->ring_wr = next_wr;
    }
}

void dorunrun_audio_catchup(DorunrunAudio *a, uint64_t sub_cycles) {
    if (sub_cycles <= a->last_sub_cyc) {
        return;
    }
    double delta = (double)(sub_cycles - a->last_sub_cyc);
    a->last_sub_cyc = sub_cycles;

    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    const double cyc_per_tick = 16.0; /* 4 MHz / 250 kHz */
    const double ticks_per_sample = (DORUNRUN_SN_STEP_HZ / (double)DORUNRUN_AUDIO_RATE) * spd;

    a->tick_accum += delta;
    while (a->tick_accum >= cyc_per_tick) {
        a->tick_accum -= cyc_per_tick;
        int32_t sum = sn76489_step(&a->sn[0]) +
                      sn76489_step(&a->sn[1]) +
                      sn76489_step(&a->sn[2]) +
                      sn76489_step(&a->sn[3]);
        a->sample_sum += (double)sum * 0.25;
        a->sample_cnt++;
        a->sample_accum += 1.0;

        if (a->sample_accum >= ticks_per_sample) {
            a->sample_accum -= ticks_per_sample;
            emit_sample(a);
        }
    }
}

void dorunrun_audio_write(DorunrunAudio *a, int chip, uint8_t data, uint64_t sub_cycles) {
    if (chip < 0 || chip > 3) {
        return;
    }
    dorunrun_audio_catchup(a, sub_cycles);
    sn76489_write(&a->sn[chip], data);
    a->sn_writes[chip]++;
}

int dorunrun_audio_open_waveout(DorunrunAudio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 2;
    wfx.nSamplesPerSec = DORUNRUN_AUDIO_RATE;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = (WORD)(wfx.nChannels * (wfx.wBitsPerSample / 8));
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

    MMRESULT res = waveOutOpen(&a->hwo, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL);
    if (res != MMSYSERR_NOERROR) {
        fprintf(stderr, "[WARN] Could not open waveOut (err=%u); running without audio.\n", (unsigned)res);
        return 0;
    }

    memset(a->whdr, 0, sizeof(a->whdr));
    memset(a->wbuf, 0, sizeof(a->wbuf));
    for (int i = 0; i < DORUNRUN_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(DORUNRUN_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->waveout_open = 1;
    return 1;
}

void dorunrun_audio_close_waveout(DorunrunAudio *a) {
    if (!a->waveout_open) {
        return;
    }
    waveOutReset(a->hwo);
    for (int i = 0; i < DORUNRUN_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void dorunrun_audio_clear_buffers(DorunrunAudio *a) {
    a->ring_rd = a->ring_wr;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < DORUNRUN_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
    }
}

void dorunrun_audio_submit(DorunrunAudio *a) {
    if (!a->waveout_open) {
        return;
    }
    for (int i = 0; i < DORUNRUN_WAVEOUT_BUFS; i++) {
        if ((a->whdr[i].dwFlags & WHDR_DONE) == 0) {
            continue;
        }
        uint32_t avail = (a->ring_wr - a->ring_rd) & (DORUNRUN_RING_SAMPLES - 1u);
        if (avail < DORUNRUN_WAVEOUT_SAMPLES) {
            break;
        }
        int16_t *dst = a->wbuf[i];
        for (int s = 0; s < DORUNRUN_WAVEOUT_SAMPLES; s++) {
            int16_t v = a->muted ? 0 : a->ring[a->ring_rd];
            a->ring_rd = (a->ring_rd + 1u) & (DORUNRUN_RING_SAMPLES - 1u);
            dst[s * 2 + 0] = v;
            dst[s * 2 + 1] = v;
        }
        waveOutWrite(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
}

void dorunrun_audio_save(const DorunrunAudio *a, DorunrunAudioSave *out) {
    memset(out, 0, sizeof(*out));
    for (int i = 0; i < 4; i++) {
        out->sn[i] = a->sn[i].st;
        out->sn_writes[i] = a->sn_writes[i];
    }
    out->last_sub_cyc = a->last_sub_cyc;
    out->tick_accum = a->tick_accum;
    out->sample_accum = a->sample_accum;
    out->sample_sum = a->sample_sum;
    out->sample_cnt = a->sample_cnt;
    out->dc_x1 = a->dc_x1;
    out->dc_y1 = a->dc_y1;
}

void dorunrun_audio_restore(DorunrunAudio *a, const DorunrunAudioSave *in) {
    for (int i = 0; i < 4; i++) {
        a->sn[i].st = in->sn[i];
        a->sn_writes[i] = in->sn_writes[i];
    }
    a->last_sub_cyc = in->last_sub_cyc;
    a->tick_accum = in->tick_accum;
    a->sample_accum = in->sample_accum;
    a->sample_sum = in->sample_sum;
    a->sample_cnt = in->sample_cnt;
    a->dc_x1 = in->dc_x1;
    a->dc_y1 = in->dc_y1;
    a->dc_r = exp(-2.0 * M_PI * 15.0 / (double)DORUNRUN_AUDIO_RATE);
    a->ring_rd = 0;
    a->ring_wr = 0;
}

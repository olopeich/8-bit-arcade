#include "audio.h"

#include <stdio.h>
#include <string.h>

/* Green Beret (Konami GX577) clocks:
 *   Z80      = 18.432 MHz / 6  = 3,072,000 Hz
 *   SN76489A = 18.432 MHz / 12 = 1,536,000 Hz
 *   Divided  = 1.536 MHz / 16  =    96,000 Hz (1 tick per 32 Z80 cycles)
 */
#define SN_RATE_HZ       96000.0
#define SN_TICKS_PER_OUT (SN_RATE_HZ / (double)GBERET_AUDIO_RATE)

void gberet_audio_init(GberetAudio *a) {
    memset(a, 0, sizeof(*a));
    sn76489_init(&a->sn);
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
}

void gberet_audio_reset(GberetAudio *a, uint64_t z80_cycles) {
    sn76489_reset(&a->sn);
    a->last_z80_cycles = z80_cycles;
    a->sn_cyc_accum = 0.0;
    a->out_accum = 0.0;
    a->mix_sum = 0.0;
    a->mix_count = 0;
    a->hpf_prev_in = 0.0;
    a->hpf_prev_out = 0.0;
    a->pcm_count = 0;
    a->samples_generated = 0;
    a->peak_sample = 0;
    gberet_audio_clear_buffers(a);
}

static void emit_sample(GberetAudio *a, double val) {
    /* 1st-order DC-blocking HPF to center unipolar SN76489A output. */
    double y = val - a->hpf_prev_in + 0.996 * a->hpf_prev_out;
    a->hpf_prev_in = val;
    a->hpf_prev_out = y;

    /* SN76489A max unipolar peak is 4 * 8191 = 32764 (~+-16382 AC). */
    double scaled = y * 1.15;
    if (scaled > 32767.0) scaled = 32767.0;
    if (scaled < -32767.0) scaled = -32767.0;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < GBERET_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx] = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

void gberet_audio_catchup(GberetAudio *a, uint64_t z80_cycles) {
    if (!a->enabled) {
        a->last_z80_cycles = z80_cycles;
        return;
    }
    if (z80_cycles <= a->last_z80_cycles) {
        return;
    }

    uint64_t dz = z80_cycles - a->last_z80_cycles;
    a->last_z80_cycles = z80_cycles;

    double ratio = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double step_out = SN_TICKS_PER_OUT * ratio;

    a->sn_cyc_accum += (double)dz;
    while (a->sn_cyc_accum >= 32.0) {
        a->sn_cyc_accum -= 32.0;
        int32_t samp = sn76489_step(&a->sn);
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

void gberet_audio_write(GberetAudio *a, uint64_t z80_cycles, uint8_t data) {
    gberet_audio_catchup(a, z80_cycles);
    sn76489_write(&a->sn, data);
}

void gberet_audio_save(const GberetAudio *a, GberetAudioSave *out) {
    out->sn_state = a->sn.st;
    out->last_z80_cycles = a->last_z80_cycles;
    out->sn_cyc_accum = a->sn_cyc_accum;
    out->out_accum = a->out_accum;
    out->mix_sum = a->mix_sum;
    out->mix_count = a->mix_count;
    out->hpf_prev_in = a->hpf_prev_in;
    out->hpf_prev_out = a->hpf_prev_out;
}

void gberet_audio_restore(GberetAudio *a, const GberetAudioSave *in) {
    a->sn.st = in->sn_state;
    a->last_z80_cycles = in->last_z80_cycles;
    a->sn_cyc_accum = in->sn_cyc_accum;
    a->out_accum = in->out_accum;
    a->mix_sum = in->mix_sum;
    a->mix_count = in->mix_count;
    a->hpf_prev_in = in->hpf_prev_in;
    a->hpf_prev_out = in->hpf_prev_out;
    a->pcm_count = 0;
    gberet_audio_clear_buffers(a);
}

#ifdef _WIN32
int gberet_audio_open_waveout(GberetAudio *a) {
    if (a->waveout_open) {
        return 1;
    }

    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 2;
    wfx.nSamplesPerSec = GBERET_AUDIO_RATE;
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
    for (int i = 0; i < GBERET_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(GBERET_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void gberet_audio_close_waveout(GberetAudio *a) {
    if (!a->waveout_open) {
        return;
    }
    waveOutReset(a->hwo);
    for (int i = 0; i < GBERET_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void gberet_audio_clear_buffers(GberetAudio *a) {
    a->pcm_count = 0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < GBERET_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void gberet_audio_submit(GberetAudio *a) {
    if (!a->waveout_open) {
        a->pcm_count = 0;
        return;
    }
    if (a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }

    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) {
            break;
        }
        int chunk = (remain > GBERET_WAVEOUT_SAMPLES) ? GBERET_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));

        a->wpos = (a->wpos + 1) % GBERET_WAVEOUT_BUFS;
        offset += chunk;
        remain -= chunk;
    }
    a->pcm_count = 0;
}
#else
int  gberet_audio_open_waveout(GberetAudio *a) { (void)a; return 0; }
void gberet_audio_close_waveout(GberetAudio *a) { (void)a; }
void gberet_audio_clear_buffers(GberetAudio *a) { a->pcm_count = 0; }
void gberet_audio_submit(GberetAudio *a) { a->pcm_count = 0; }
#endif

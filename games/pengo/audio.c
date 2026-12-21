#include "audio.h"

#include <stdio.h>
#include <string.h>

/* Pengo clocks:
 *   Z80       = 18.432 MHz / 6 = 3,072,000 Hz
 *   Namco WSG = 18.432 MHz / 6 / 32 = 96,000 Hz (1 tick per 32 Z80 cycles)
 */
#define WSG_RATE_HZ        96000.0
#define WSG_TICKS_PER_OUT  (WSG_RATE_HZ / (double)PENGO_AUDIO_RATE)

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

int pengo_audio_load_roms(PengoAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_file_exact(rom_dir, "pr1635.ic51", a->wsg.wave_prom, 0x0100)) {
        return 0;
    }
    a->enabled = 1;
    a->muted = 0;
    pengo_audio_reset(a, 0);
    return 1;
}

void pengo_audio_reset(PengoAudio *a, uint64_t z80_cycles) {
    namco_wsg_reset(&a->wsg);
    a->last_z80_cycles = z80_cycles;
    a->wsg_cyc_accum = 0.0;
    a->out_accum = 0.0;
    a->mix_sum = 0.0;
    a->mix_count = 0;
    a->pcm_count = 0;
    a->samples_generated = 0;
    a->peak_sample = 0;
    pengo_audio_clear_buffers(a);
}

static void emit_sample(PengoAudio *a, double val) {
    /* Max summed WSG value is ~360 (-360..+315). Scale 65 -> ~23,400 peak (no clipping). */
    double scaled = val * 65.0;
    if (scaled > 32767.0) scaled = 32767.0;
    if (scaled < -32768.0) scaled = -32768.0;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < PENGO_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx] = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

void pengo_audio_catchup(PengoAudio *a, uint64_t z80_cycles) {
    if (!a->enabled) {
        a->last_z80_cycles = z80_cycles;
        return;
    }
    if (z80_cycles <= a->last_z80_cycles) {
        return;
    }

    uint64_t dz = z80_cycles - a->last_z80_cycles;
    a->last_z80_cycles = z80_cycles;

    a->wsg_cyc_accum += (double)dz;
    while (a->wsg_cyc_accum >= 32.0) {
        a->wsg_cyc_accum -= 32.0;
        int samp = namco_wsg_tick_96k(&a->wsg);
        a->mix_sum += (double)samp;
        a->mix_count++;
        a->out_accum += 1.0;

        if (a->out_accum >= WSG_TICKS_PER_OUT * ((a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0)) {
            a->out_accum -= WSG_TICKS_PER_OUT * ((a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0);
            double avg = (a->mix_count > 0) ? (a->mix_sum / (double)a->mix_count) : 0.0;
            a->mix_sum = 0.0;
            a->mix_count = 0;
            emit_sample(a, avg);
        }
    }
}

void pengo_audio_save(const PengoAudio *a, PengoAudioSave *out) {
    out->wsg_state = a->wsg.st;
    out->last_z80_cycles = a->last_z80_cycles;
    out->wsg_cyc_accum = a->wsg_cyc_accum;
    out->out_accum = a->out_accum;
    out->mix_sum = a->mix_sum;
    out->mix_count = a->mix_count;
}

void pengo_audio_restore(PengoAudio *a, const PengoAudioSave *in) {
    a->wsg.st = in->wsg_state;
    a->last_z80_cycles = in->last_z80_cycles;
    a->wsg_cyc_accum = in->wsg_cyc_accum;
    a->out_accum = in->out_accum;
    a->mix_sum = in->mix_sum;
    a->mix_count = in->mix_count;
    a->pcm_count = 0;
    pengo_audio_clear_buffers(a);
}

#ifdef _WIN32
int pengo_audio_open_waveout(PengoAudio *a) {
    if (a->waveout_open) {
        return 1;
    }

    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 2;
    wfx.nSamplesPerSec = PENGO_AUDIO_RATE;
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
    for (int i = 0; i < PENGO_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(PENGO_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void pengo_audio_close_waveout(PengoAudio *a) {
    if (!a->waveout_open) {
        return;
    }
    waveOutReset(a->hwo);
    for (int i = 0; i < PENGO_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void pengo_audio_clear_buffers(PengoAudio *a) {
    a->pcm_count = 0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < PENGO_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void pengo_audio_submit(PengoAudio *a) {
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
        int chunk = (remain > PENGO_WAVEOUT_SAMPLES) ? PENGO_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));

        a->wpos = (a->wpos + 1) % PENGO_WAVEOUT_BUFS;
        offset += chunk;
        remain -= chunk;
    }
    a->pcm_count = 0;
}
#else
int  pengo_audio_open_waveout(PengoAudio *a) { (void)a; return 0; }
void pengo_audio_close_waveout(PengoAudio *a) { (void)a; }
void pengo_audio_clear_buffers(PengoAudio *a) { a->pcm_count = 0; }
void pengo_audio_submit(PengoAudio *a) { a->pcm_count = 0; }
#endif

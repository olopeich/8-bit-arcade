#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Clocks from dkong.h:
 *   Z80   CLOCK_1H    = 3,072,000 Hz
 *   I8035 I8035_CLOCK = 6,000,000 Hz / 15 = 400,000 machine cycles/sec
 */
#define MCU_RATE_HZ         400000.0
#define Z80_TO_MCU_RATIO    (400000.0 / 3072000.0)
#define MCU_CYC_PER_SAMPLE  (MCU_RATE_HZ / (double)DKONG_AUDIO_RATE)

/* Sallen-Key low-pass filter from dkong_a.cpp:458-461:
 *   fc = 1916 Hz, Q = 0.74
 * Discharge RC from dkong_a.cpp:450:
 *   R20 = 10k, C32 = 10uF -> tau = 0.1 s
 */
static void init_filter_coeffs(DkongAudio *a) {
    const double fs = (double)DKONG_AUDIO_RATE;
    const double fc = 1916.0;
    const double q  = 0.74;

    double w0 = 2.0 * M_PI * fc / fs;
    double cw = cos(w0);
    double sw = sin(w0);
    double alpha = sw / (2.0 * q);
    double a0 = 1.0 + alpha;

    a->b0 = ((1.0 - cw) * 0.5) / a0;
    a->b1 = (1.0 - cw) / a0;
    a->b2 = ((1.0 - cw) * 0.5) / a0;
    a->a1 = (-2.0 * cw) / a0;
    a->a2 = (1.0 - alpha) / a0;

    a->env_decay = exp(-1.0 / (0.1 * fs));
    a->dc_r = exp(-2.0 * M_PI * 15.0 / fs);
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

int dkong_audio_load_roms(DkongAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    /* s_3i_b.bin at 0x0000 and reloaded at 0x0800; s_3j_b.bin at 0x1000 */
    if (!load_file_exact(rom_dir, "s_3i_b.bin", &a->mcu.rom[0x0000], 0x0800) ||
        !load_file_exact(rom_dir, "s_3j_b.bin", &a->mcu.rom[0x1000], 0x0800)) {
        return 0;
    }
    memcpy(&a->mcu.rom[0x0800], &a->mcu.rom[0x0000], 0x0800);

    init_filter_coeffs(a);
    dkong_discrete_init(&a->disc, (double)DKONG_AUDIO_RATE);
    a->enabled = 1;
    a->muted = 0;
    dkong_audio_reset(a, 0);
    return 1;
}

void dkong_audio_reset(DkongAudio *a, uint64_t z80_cycles) {
    i8035_reset(&a->mcu);
    dkong_discrete_reset(&a->disc);
    a->last_z80_cycles = z80_cycles;
    a->mcu_cyc_accum = 0.0;
    a->sample_cyc_accum = 0.0;
    a->env = 1.0;
    a->lpf_z1 = 0.0;
    a->lpf_z2 = 0.0;
    a->dc_prev_in = 0.0;
    a->dc_prev_out = 0.0;
    a->pcm_count = 0;
    a->samples_generated = 0;
    a->peak_sample = 0;
    dkong_audio_clear_buffers(a);
}

void dkong_audio_set_discrete(DkongAudio *a, uint8_t bit_idx, uint8_t val) {
    if (bit_idx <= 2u) {
        dkong_discrete_set_input(&a->disc, (int)bit_idx, (val & 1u) != 0u);
    }
}

static void generate_sample(DkongAudio *a) {
    /* DS_DISCHARGE_INV goes through DISCRETE_INPUT_NOT (dkong_a.cpp:353):
     *   P2.7 == 0 -> discharge active (env decays with R20*C32 = 0.1s)
     *   P2.7 == 1 -> normal DAC output (full volume, env = 1.0)
     */
    double dac_v = ((double)a->mcu.st.dac / 256.0) * 5.0;
    if ((a->mcu.st.vp2 & 0x80u) == 0u) {
        a->env *= a->env_decay;
    } else {
        a->env = 1.0;
    }
    double x = dac_v * a->env;

    /* 2nd-order Sallen-Key low-pass (direct form II transposed, fc=1916 Hz, Q=0.74) */
    double dac_filt = a->b0 * x + a->lpf_z1;
    a->lpf_z1 = a->b1 * x - a->a1 * dac_filt + a->lpf_z2;
    a->lpf_z2 = a->b2 * x - a->a2 * dac_filt;

    /* Mix Stomp + Jump + Walk + DAC using exact dkong_mixer_desc */
    double mixed = dkong_discrete_step(&a->disc, dac_filt);

    /* Gentle DC blocker (~15 Hz) */
    double out = mixed - a->dc_prev_in + a->dc_r * a->dc_prev_out;
    a->dc_prev_in = mixed;
    a->dc_prev_out = out;

    double scaled = out * 45000.0;
    if (scaled > 32767.0) scaled = 32767.0;
    if (scaled < -32768.0) scaled = -32768.0;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < DKONG_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx] = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

void dkong_audio_catchup(DkongAudio *a, uint64_t z80_cycles) {
    if (!a->enabled) {
        a->last_z80_cycles = z80_cycles;
        return;
    }
    if (z80_cycles <= a->last_z80_cycles) {
        return;
    }

    uint64_t dz = z80_cycles - a->last_z80_cycles;
    a->last_z80_cycles = z80_cycles;

    a->mcu_cyc_accum += (double)dz * Z80_TO_MCU_RATIO;
    while (a->mcu_cyc_accum >= 1.0) {
        int used = i8035_step(&a->mcu);
        a->mcu_cyc_accum -= (double)used;
        a->sample_cyc_accum += (double)used;

        while (a->sample_cyc_accum >= MCU_CYC_PER_SAMPLE * ((a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0)) {
            a->sample_cyc_accum -= MCU_CYC_PER_SAMPLE * ((a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0);
            generate_sample(a);
        }
    }
}

void dkong_audio_save(const DkongAudio *a, DkongAudioSave *out) {
    out->mcu_state = a->mcu.st;
    out->disc = a->disc;
    out->last_z80_cycles = a->last_z80_cycles;
    out->mcu_cyc_accum = a->mcu_cyc_accum;
    out->sample_cyc_accum = a->sample_cyc_accum;
    out->env = a->env;
    out->lpf_z1 = a->lpf_z1;
    out->lpf_z2 = a->lpf_z2;
    out->dc_prev_in = a->dc_prev_in;
    out->dc_prev_out = a->dc_prev_out;
}

void dkong_audio_restore(DkongAudio *a, const DkongAudioSave *in) {
    a->mcu.st = in->mcu_state;
    a->disc = in->disc;
    a->last_z80_cycles = in->last_z80_cycles;
    a->mcu_cyc_accum = in->mcu_cyc_accum;
    a->sample_cyc_accum = in->sample_cyc_accum;
    a->env = in->env;
    a->lpf_z1 = in->lpf_z1;
    a->lpf_z2 = in->lpf_z2;
    a->dc_prev_in = in->dc_prev_in;
    a->dc_prev_out = in->dc_prev_out;
    a->pcm_count = 0;
    dkong_audio_clear_buffers(a);
}

#ifdef _WIN32
int dkong_audio_open_waveout(DkongAudio *a) {
    if (a->waveout_open) {
        return 1;
    }

    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 2;
    wfx.nSamplesPerSec = DKONG_AUDIO_RATE;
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
    for (int i = 0; i < DKONG_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(DKONG_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE; /* mark ready for initial fill */
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void dkong_audio_close_waveout(DkongAudio *a) {
    if (!a->waveout_open) {
        return;
    }
    waveOutReset(a->hwo);
    for (int i = 0; i < DKONG_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void dkong_audio_clear_buffers(DkongAudio *a) {
    a->pcm_count = 0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < DKONG_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void dkong_audio_submit(DkongAudio *a) {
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
            /* All buffers busy: drop without blocking video */
            break;
        }
        int chunk = (remain > DKONG_WAVEOUT_SAMPLES) ? DKONG_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));

        a->wpos = (a->wpos + 1) % DKONG_WAVEOUT_BUFS;
        offset += chunk;
        remain -= chunk;
    }
    a->pcm_count = 0;
}
#else
int  dkong_audio_open_waveout(DkongAudio *a) { (void)a; return 0; }
void dkong_audio_close_waveout(DkongAudio *a) { (void)a; }
void dkong_audio_clear_buffers(DkongAudio *a) { a->pcm_count = 0; }
void dkong_audio_submit(DkongAudio *a) { a->pcm_count = 0; }
#endif

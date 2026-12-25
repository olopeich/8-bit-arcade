#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Mario Bros. exact clocks from MAME mario.cpp:834, 873:
 *   Main Z80 = 8 MHz / 2 = 4.000 MHz
 *   M58715 / I8039 = 11 MHz / 15 = 733,333.333 machine cycles/sec
 */
#define MCU_RATE_HZ        (11000000.0 / 15.0)
#define Z80_TO_MCU_RATIO   (MCU_RATE_HZ / 4000000.0)
#define MCU_CYC_PER_SAMPLE (MCU_RATE_HZ / (double)MARIO_AUDIO_RATE)

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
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

int mario_audio_load_roms(MarioAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "tma1-c-6k_e.6k", a->mcu.rom, sizeof(a->mcu.rom))) {
        return 0;
    }
    a->dc_r = exp(-2.0 * M_PI * 18.0 / (double)MARIO_AUDIO_RATE);
    mario_discrete_init(&a->disc, (double)MARIO_AUDIO_RATE);
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    mario_audio_reset(a, 0);
    return 1;
}

void mario_audio_reset(MarioAudio *a, uint64_t z80_cycles) {
    i8039_reset(&a->mcu);
    mario_discrete_reset(&a->disc);
    a->last_z80_cycles = z80_cycles;
    a->mcu_cyc_accum = 0.0;
    a->sample_cyc_accum = 0.0;
    a->dc_prev_in = 0.0;
    a->dc_prev_out = 0.0;
    a->dc_r = exp(-2.0 * M_PI * 18.0 / (double)MARIO_AUDIO_RATE);
    a->pcm_count = 0;
    a->samples_generated = 0;
    a->peak_sample = 0;
    mario_audio_clear_buffers(a);
}

static void generate_sample(MarioAudio *a) {
    /* Normalize 8-bit DAC (0..255) centered around 0 */
    double dac_v = ((double)a->mcu.st.dac - 128.0) / 128.0;
    double mixed = mario_discrete_step(&a->disc, dac_v);

    double out = mixed - a->dc_prev_in + a->dc_r * a->dc_prev_out;
    a->dc_prev_in = mixed;
    a->dc_prev_out = out;

    double scaled = out * 24000.0;
    if (scaled > 32767.0)  scaled = 32767.0;
    if (scaled < -32768.0) scaled = -32768.0;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < MARIO_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx + 0] = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

void mario_audio_catchup(MarioAudio *a, uint64_t z80_cycles) {
    if (!a->enabled) {
        a->last_z80_cycles = z80_cycles;
        return;
    }
    if (z80_cycles <= a->last_z80_cycles) {
        return;
    }

    uint64_t dz = z80_cycles - a->last_z80_cycles;
    a->last_z80_cycles = z80_cycles;

    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = MCU_CYC_PER_SAMPLE * spd;

    a->mcu_cyc_accum += (double)dz * Z80_TO_MCU_RATIO;
    while (a->mcu_cyc_accum >= 1.0) {
        int used = i8039_step(&a->mcu);
        a->mcu_cyc_accum -= (double)used;
        a->sample_cyc_accum += (double)used;

        while (a->sample_cyc_accum >= cyc_per_samp) {
            a->sample_cyc_accum -= cyc_per_samp;
            generate_sample(a);
        }
    }
}

void mario_audio_latch0_w(MarioAudio *a, uint64_t z80_cycles, uint8_t val) {
    mario_audio_catchup(a, z80_cycles);
    i8039_set_latch0(&a->mcu, val);
}

void mario_audio_samples_w(MarioAudio *a, uint64_t z80_cycles, uint8_t off, uint8_t val) {
    mario_audio_catchup(a, z80_cycles);
    uint8_t bit = val & 1u;
    switch (off & 7u) {
        case 0: /* death -> MCU INT */
            i8039_set_irq(&a->mcu, bit);
            break;
        case 1: /* get coin -> T0 */
        case 2: /* ice -> T1 */
            i8039_set_latch3_bit(&a->mcu, (uint8_t)(off - 1u), bit);
            break;
        case 3: /* crab */
        case 4: /* turtle */
        case 5: /* fly */
        case 6: /* coin */
            i8039_set_latch1_bit(&a->mcu, (uint8_t)(off - 3u), bit);
            break;
        case 7: /* skid */
            mario_discrete_set_skid(&a->disc, bit);
            break;
    }
}

void mario_audio_walk_w(MarioAudio *a, uint64_t z80_cycles, int player) {
    mario_audio_catchup(a, z80_cycles);
    mario_discrete_trigger_walk(&a->disc, player);
}

void mario_audio_save(const MarioAudio *a, MarioAudioSave *out) {
    out->mcu_state = a->mcu.st;
    out->disc = a->disc;
    out->last_z80_cycles = a->last_z80_cycles;
    out->mcu_cyc_accum = a->mcu_cyc_accum;
    out->sample_cyc_accum = a->sample_cyc_accum;
    out->dc_prev_in = a->dc_prev_in;
    out->dc_prev_out = a->dc_prev_out;
}

void mario_audio_restore(MarioAudio *a, const MarioAudioSave *in) {
    a->mcu.st = in->mcu_state;
    a->disc = in->disc;
    a->last_z80_cycles = in->last_z80_cycles;
    a->mcu_cyc_accum = in->mcu_cyc_accum;
    a->sample_cyc_accum = in->sample_cyc_accum;
    a->dc_prev_in = in->dc_prev_in;
    a->dc_prev_out = in->dc_prev_out;
    a->dc_r = exp(-2.0 * M_PI * 18.0 / (double)MARIO_AUDIO_RATE);
    a->pcm_count = 0;
    mario_audio_clear_buffers(a);
}

#ifdef _WIN32
int mario_audio_open_waveout(MarioAudio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = MARIO_AUDIO_RATE;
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
    for (int i = 0; i < MARIO_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(MARIO_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void mario_audio_close_waveout(MarioAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < MARIO_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void mario_audio_clear_buffers(MarioAudio *a) {
    a->pcm_count = 0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < MARIO_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void mario_audio_submit(MarioAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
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
        int chunk = (remain > MARIO_WAVEOUT_SAMPLES) ? MARIO_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % MARIO_WAVEOUT_BUFS;
        offset += chunk;
        remain -= chunk;
    }
    a->pcm_count = 0;
}
#else
int  mario_audio_open_waveout(MarioAudio *a) { (void)a; return 0; }
void mario_audio_close_waveout(MarioAudio *a) { (void)a; }
void mario_audio_clear_buffers(MarioAudio *a) { a->pcm_count = 0; }
void mario_audio_submit(MarioAudio *a) { a->pcm_count = 0; }
#endif

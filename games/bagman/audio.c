#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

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

int bagman_audio_load_roms(BagmanAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_file_exact(rom_dir, "r6.bin",     a->ctrl_prom,          sizeof(a->ctrl_prom)) ||
        !load_file_exact(rom_dir, "r9_b11.bin", &a->speech_rom[0x0000], 0x1000) ||
        !load_file_exact(rom_dir, "t9_b12.bin", &a->speech_rom[0x1000], 0x1000)) {
        return 0;
    }
    a->dc_r = exp(-2.0 * M_PI * 15.0 / (double)BAGMAN_AUDIO_RATE);
    a->speed_ratio = 1.0;
    ay8910_init(&a->ay, BAGMAN_AY_CLOCK_HZ);
    tms5110_init(&a->tms, a->ctrl_prom, a->speech_rom);
    return 1;
}

void bagman_audio_reset(BagmanAudio *a, uint64_t z80_cycles) {
    ay8910_reset(&a->ay);
    tms5110_reset(&a->tms);
    memset(a->tms_latch, 0, sizeof(a->tms_latch));
    a->tms_prev = 0;
    a->tms_curr = 0;
    a->tms_phase = 0.0;
    a->tms_lpf = 0.0;
    a->tms_prom_accum = 0.0;
    a->tms_smp_accum = 0.0;
    a->last_z80_cyc = z80_cycles;
    a->z80_sample_accum = 0.0;
    a->dc_x1 = 0.0;
    a->dc_y1 = 0.0;
    a->dc_r = exp(-2.0 * M_PI * 15.0 / (double)BAGMAN_AUDIO_RATE);
    a->ay_writes = 0;
    a->speech_triggers = 0;
    a->peak_sample = 0;
    a->ring_rd = 0;
    a->ring_wr = 0;
}

void bagman_audio_set_input_callbacks(BagmanAudio *a, AyPortReadCb pa, AyPortReadCb pb, void *user) {
    a->ay.port_a_r = pa;
    a->ay.port_b_r = pb;
    a->ay.user = user;
}

static void step_tms_clocks(BagmanAudio *a, double delta_z80) {
    const double z80_per_prom = BAGMAN_Z80_CLOCK_HZ / BAGMAN_TMS_PROM_HZ; /* 9.6 */
    const double z80_per_smp  = BAGMAN_Z80_CLOCK_HZ / BAGMAN_TMS_RATE_HZ; /* 384.0 */

    a->tms_prom_accum += delta_z80;
    a->tms_smp_accum += delta_z80;

    /* Advance TMSPROM (320 kHz) and TMS5110A (8 kHz) in chronological lockstep */
    while (a->tms_prom_accum >= z80_per_prom || a->tms_smp_accum >= z80_per_smp) {
        if (a->tms_prom_accum >= z80_per_prom &&
            (a->tms_smp_accum < z80_per_smp || a->tms_prom_accum <= a->tms_smp_accum * (z80_per_prom / z80_per_smp) + z80_per_prom)) {
            a->tms_prom_accum -= z80_per_prom;
            tmsprom_tick(&a->tms);
        } else {
            a->tms_smp_accum -= z80_per_smp;
            a->tms_prev = a->tms_curr;
            a->tms_curr = tms5110_step_sample(&a->tms);
            a->tms_phase = 0.0;
        }
    }
}

static void emit_sample(BagmanAudio *a, double z80_per_sample) {
    float ay_s = ay8910_sample(&a->ay, (double)BAGMAN_AUDIO_RATE);

    /* Linear interpolation of 8 kHz TMS5110A output + 1-pole ~3.5 kHz low-pass */
    double frac = a->tms_smp_accum / (BAGMAN_Z80_CLOCK_HZ / BAGMAN_TMS_RATE_HZ);
    if (frac < 0.0) frac = 0.0;
    if (frac > 1.0) frac = 1.0;
    double tms_raw = ((double)a->tms_prev + ((double)a->tms_curr - (double)a->tms_prev) * frac) / 32768.0;
    const double lpf_alpha = 0.39; /* ~3.5 kHz @ 44.1 kHz */
    a->tms_lpf += lpf_alpha * (tms_raw - a->tms_lpf);
    (void)z80_per_sample;

    double mixed = (double)ay_s * 0.40 + a->tms_lpf * 0.65;
    double y = mixed - a->dc_x1 + a->dc_r * a->dc_y1;
    a->dc_x1 = mixed;
    a->dc_y1 = y;

    int32_t s = (int32_t)(y * 22000.0);
    if (s > 32767)  s = 32767;
    if (s < -32768) s = -32768;

    int32_t abs_s = (s < 0) ? -s : s;
    if (abs_s > a->peak_sample) {
        a->peak_sample = (int16_t)abs_s;
    }

    uint32_t next_wr = (a->ring_wr + 1u) & (BAGMAN_RING_SAMPLES - 1u);
    if (next_wr != a->ring_rd) {
        a->ring[a->ring_wr] = (int16_t)s;
        a->ring_wr = next_wr;
    }
}

void bagman_audio_catchup(BagmanAudio *a, uint64_t z80_cycles) {
    if (z80_cycles <= a->last_z80_cyc) {
        return;
    }
    double delta = (double)(z80_cycles - a->last_z80_cyc);
    a->last_z80_cyc = z80_cycles;

    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double z80_per_sample = (BAGMAN_Z80_CLOCK_HZ / (double)BAGMAN_AUDIO_RATE) * spd;
    a->z80_sample_accum += delta;

    while (a->z80_sample_accum >= z80_per_sample) {
        a->z80_sample_accum -= z80_per_sample;
        step_tms_clocks(a, z80_per_sample);
        emit_sample(a, z80_per_sample);
    }
}

void bagman_audio_ay_addr_w(BagmanAudio *a, uint8_t addr, uint64_t z80_cycles) {
    bagman_audio_catchup(a, z80_cycles);
    ay8910_write_addr(&a->ay, addr);
}

void bagman_audio_ay_data_w(BagmanAudio *a, uint8_t data, uint64_t z80_cycles) {
    bagman_audio_catchup(a, z80_cycles);
    ay8910_write_data(&a->ay, data);
    a->ay_writes++;
}

uint8_t bagman_audio_ay_data_r(BagmanAudio *a) {
    return ay8910_read_data(&a->ay);
}

void bagman_audio_speech_latch_w(BagmanAudio *a, uint8_t bit, uint8_t val, uint64_t z80_cycles) {
    bagman_audio_catchup(a, z80_cycles);
    uint8_t b = bit & 7u;
    uint8_t v = val & 1u;
    uint8_t prev = a->tms_latch[b];
    a->tms_latch[b] = v;

    /* MAME bagman_state::tmsprom_bit_w / csq0_w / csq1_w (bagman.cpp:100-117) */
    if (b <= 2u) {
        uint8_t sel = (uint8_t)((a->tms_latch[0] << 2) | (a->tms_latch[1] << 1) | a->tms_latch[2]);
        tmsprom_bit_w(&a->tms, (uint8_t)(7u - sel));
    } else if (b == 3u) {
        if (v && !prev) {
            a->speech_triggers++;
        }
        tmsprom_enable_w(&a->tms, (int)v);
    } else if (b == 4u) {
        tmsprom_rom_csq_w(&a->tms, 0, (int)v);
    } else if (b == 5u) {
        if (v || a->tms_latch[4]) {
            tmsprom_rom_csq_w(&a->tms, 1, (int)v);
        }
    }
}

int bagman_audio_open_waveout(BagmanAudio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 2;
    wfx.nSamplesPerSec = BAGMAN_AUDIO_RATE;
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
    for (int i = 0; i < BAGMAN_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(BAGMAN_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->waveout_open = 1;
    return 1;
}

void bagman_audio_close_waveout(BagmanAudio *a) {
    if (!a->waveout_open) {
        return;
    }
    waveOutReset(a->hwo);
    for (int i = 0; i < BAGMAN_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void bagman_audio_clear_buffers(BagmanAudio *a) {
    a->ring_rd = a->ring_wr;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < BAGMAN_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
    }
}

void bagman_audio_submit(BagmanAudio *a) {
    if (!a->waveout_open) {
        return;
    }
    for (int i = 0; i < BAGMAN_WAVEOUT_BUFS; i++) {
        if ((a->whdr[i].dwFlags & WHDR_DONE) == 0) {
            continue;
        }
        uint32_t avail = (a->ring_wr - a->ring_rd) & (BAGMAN_RING_SAMPLES - 1u);
        if (avail < BAGMAN_WAVEOUT_SAMPLES) {
            break;
        }
        int16_t *dst = a->wbuf[i];
        for (int s = 0; s < BAGMAN_WAVEOUT_SAMPLES; s++) {
            int16_t v = a->muted ? 0 : a->ring[a->ring_rd];
            a->ring_rd = (a->ring_rd + 1u) & (BAGMAN_RING_SAMPLES - 1u);
            dst[s * 2 + 0] = v;
            dst[s * 2 + 1] = v;
        }
        waveOutWrite(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
}

void bagman_audio_save(const BagmanAudio *a, BagmanAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->ay = a->ay;
    out->ay.port_a_w = NULL;
    out->ay.port_b_w = NULL;
    out->ay.port_a_r = NULL;
    out->ay.port_b_r = NULL;
    out->ay.user = NULL;
    out->tms = a->tms;
    out->tms.ctrl_prom = NULL;
    out->tms.speech_rom = NULL;
    memcpy(out->tms_latch, a->tms_latch, sizeof(out->tms_latch));
    out->tms_prev = a->tms_prev;
    out->tms_curr = a->tms_curr;
    out->tms_phase = a->tms_phase;
    out->tms_lpf = a->tms_lpf;
    out->tms_prom_accum = a->tms_prom_accum;
    out->tms_smp_accum = a->tms_smp_accum;
    out->last_z80_cyc = (double)a->last_z80_cyc;
    out->z80_sample_accum = a->z80_sample_accum;
    out->dc_x1 = a->dc_x1;
    out->dc_y1 = a->dc_y1;
    out->ay_writes = a->ay_writes;
    out->speech_triggers = a->speech_triggers;
}

void bagman_audio_restore(BagmanAudio *a, const BagmanAudioSave *in) {
    a->ay = in->ay;
    a->ay.port_a_w = NULL;
    a->ay.port_b_w = NULL;
    a->ay.port_a_r = NULL;
    a->ay.port_b_r = NULL;
    a->ay.user = NULL;
    a->tms = in->tms;
    a->tms.ctrl_prom = a->ctrl_prom;
    a->tms.speech_rom = a->speech_rom;
    a->tms.rom_mask = 0x0FFFu;
    memcpy(a->tms_latch, in->tms_latch, sizeof(a->tms_latch));
    a->tms_prev = in->tms_prev;
    a->tms_curr = in->tms_curr;
    a->tms_phase = in->tms_phase;
    a->tms_lpf = in->tms_lpf;
    a->tms_prom_accum = in->tms_prom_accum;
    a->tms_smp_accum = in->tms_smp_accum;
    a->last_z80_cyc = (uint64_t)in->last_z80_cyc;
    a->z80_sample_accum = in->z80_sample_accum;
    a->dc_x1 = in->dc_x1;
    a->dc_y1 = in->dc_y1;
    a->dc_r = exp(-2.0 * M_PI * 15.0 / (double)BAGMAN_AUDIO_RATE);
    a->ay_writes = in->ay_writes;
    a->speech_triggers = in->speech_triggers;
    a->ring_rd = 0;
    a->ring_wr = 0;
}

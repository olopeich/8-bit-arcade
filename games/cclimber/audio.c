#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static void on_ay_port_a_w(void *user, uint8_t val) {
    CclimberAudio *a = (CclimberAudio *)user;
    a->start_addr = val;
}

static void on_ay_port_b_w(void *user, uint8_t val) {
    CclimberAudio *a = (CclimberAudio *)user;
    a->loop_addr = val;
}

static void attach_ay_callbacks(CclimberAudio *a) {
    a->ay.port_a_w = on_ay_port_a_w;
    a->ay.port_b_w = on_ay_port_b_w;
    a->ay.user = a;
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

int cclimber_audio_load_roms(CclimberAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_file_exact(rom_dir, "cc13", &a->sample_rom[0x0000], 0x1000) ||
        !load_file_exact(rom_dir, "cc12", &a->sample_rom[0x1000], 0x1000)) {
        return 0;
    }
    a->dc_r = exp(-2.0 * M_PI * 15.0 / (double)CCLIMBER_AUDIO_RATE);
    ay8910_init(&a->ay, CCLIMBER_AY_CLOCK_HZ);
    attach_ay_callbacks(a);
    return 1;
}

void cclimber_audio_reset(CclimberAudio *a, uint64_t z80_cycles) {
    ay8910_reset(&a->ay);
    attach_ay_callbacks(a);
    a->sample_addr = 0;
    a->start_addr = 0;
    a->loop_addr = 0;
    a->sample_rate = 0;
    a->sample_volume = 0;
    a->sample_trigger = 0;
    a->dac_level = 0.0f;
    a->pcm_z80_accum = 0.0;
    a->last_z80_cyc = z80_cycles;
    a->z80_sample_accum = 0.0;
    a->dc_x1 = 0.0;
    a->dc_y1 = 0.0;
    a->dc_r = exp(-2.0 * M_PI * 15.0 / (double)CCLIMBER_AUDIO_RATE);
    a->ay_writes = 0;
    a->pcm_triggers = 0;
    a->peak_sample = 0;
    a->ring_rd = 0;
    a->ring_wr = 0;
}

static void pcm_step(CclimberAudio *a) {
    /* MAME cclimber_audio_device::sample_tick (cclimber_a.cpp:109-123) */
    uint8_t data = a->sample_rom[(a->sample_addr >> 1) & 0x1FFFu];
    uint8_t nibble = (a->sample_addr & 1u) ? (uint8_t)(data & 0x0Fu) : (uint8_t)(data >> 4);
    a->dac_level = ((float)nibble / 7.5f) - 1.0f;

    if (a->sample_trigger) {
        a->sample_addr++;
    }
    if (data == 0x70u) {
        a->sample_addr = (uint16_t)(a->loop_addr * 64u);
    }
}

static void emit_sample(CclimberAudio *a) {
    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double z80_per_sample = (CCLIMBER_Z80_CLOCK_HZ / (double)CCLIMBER_AUDIO_RATE) * spd;
    /* Advance 4-bit PCM sample timer (768 kHz = Z80 / 4, period = 256 - sample_rate) */
    double pcm_period_z80 = 4.0 * (double)(256u - (unsigned)a->sample_rate);
    a->pcm_z80_accum += z80_per_sample;
    while (a->pcm_z80_accum >= pcm_period_z80) {
        a->pcm_z80_accum -= pcm_period_z80;
        pcm_step(a);
    }

    float ay_s = ay8910_sample(&a->ay, (double)CCLIMBER_AUDIO_RATE);
    float pcm_gain = (float)(a->sample_volume & 0x1Fu) / 31.0f;
    float pcm_s = a->dac_level * pcm_gain;

    double mixed = (double)ay_s * 0.55 + (double)pcm_s * 0.45;
    double y = mixed - a->dc_x1 + a->dc_r * a->dc_y1;
    a->dc_x1 = mixed;
    a->dc_y1 = y;

    int32_t s = (int32_t)(y * 18000.0);
    if (s > 32767)  s = 32767;
    if (s < -32768) s = -32768;

    int32_t abs_s = (s < 0) ? -s : s;
    if (abs_s > a->peak_sample) {
        a->peak_sample = (int16_t)abs_s;
    }

    uint32_t next_wr = (a->ring_wr + 1u) & (CCLIMBER_RING_SAMPLES - 1u);
    if (next_wr != a->ring_rd) {
        a->ring[a->ring_wr] = (int16_t)s;
        a->ring_wr = next_wr;
    }
}

void cclimber_audio_catchup(CclimberAudio *a, uint64_t z80_cycles) {
    if (z80_cycles <= a->last_z80_cyc) {
        return;
    }
    double delta = (double)(z80_cycles - a->last_z80_cyc);
    a->last_z80_cyc = z80_cycles;

    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double z80_per_sample = (CCLIMBER_Z80_CLOCK_HZ / (double)CCLIMBER_AUDIO_RATE) * spd;
    a->z80_sample_accum += delta;
    while (a->z80_sample_accum >= z80_per_sample) {
        a->z80_sample_accum -= z80_per_sample;
        emit_sample(a);
    }
}

void cclimber_audio_ay_addr_w(CclimberAudio *a, uint8_t addr, uint64_t z80_cycles) {
    cclimber_audio_catchup(a, z80_cycles);
    ay8910_write_addr(&a->ay, addr);
}

void cclimber_audio_ay_data_w(CclimberAudio *a, uint8_t data, uint64_t z80_cycles) {
    cclimber_audio_catchup(a, z80_cycles);
    ay8910_write_data(&a->ay, data);
    a->ay_writes++;
}

uint8_t cclimber_audio_ay_data_r(CclimberAudio *a) {
    return ay8910_read_data(&a->ay);
}

void cclimber_audio_sample_rate_w(CclimberAudio *a, uint8_t data, uint64_t z80_cycles) {
    cclimber_audio_catchup(a, z80_cycles);
    a->sample_rate = data;
}

void cclimber_audio_sample_volume_w(CclimberAudio *a, uint8_t data, uint64_t z80_cycles) {
    cclimber_audio_catchup(a, z80_cycles);
    a->sample_volume = data;
}

void cclimber_audio_sample_trigger_w(CclimberAudio *a, int state, uint64_t z80_cycles) {
    cclimber_audio_catchup(a, z80_cycles);
    uint8_t st = state ? 1u : 0u;
    if (st && !a->sample_trigger) {
        a->sample_addr = (uint16_t)(a->start_addr * 64u);
        a->pcm_triggers++;
    }
    a->sample_trigger = st;
}

int cclimber_audio_open_waveout(CclimberAudio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 2;
    wfx.nSamplesPerSec = CCLIMBER_AUDIO_RATE;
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
    for (int i = 0; i < CCLIMBER_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(CCLIMBER_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->waveout_open = 1;
    return 1;
}

void cclimber_audio_close_waveout(CclimberAudio *a) {
    if (!a->waveout_open) {
        return;
    }
    waveOutReset(a->hwo);
    for (int i = 0; i < CCLIMBER_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void cclimber_audio_clear_buffers(CclimberAudio *a) {
    a->ring_rd = a->ring_wr;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < CCLIMBER_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
    }
}

void cclimber_audio_submit(CclimberAudio *a) {
    if (!a->waveout_open) {
        return;
    }
    for (int i = 0; i < CCLIMBER_WAVEOUT_BUFS; i++) {
        if ((a->whdr[i].dwFlags & WHDR_DONE) == 0) {
            continue;
        }
        uint32_t avail = (a->ring_wr - a->ring_rd) & (CCLIMBER_RING_SAMPLES - 1u);
        if (avail < CCLIMBER_WAVEOUT_SAMPLES) {
            break;
        }
        int16_t *dst = a->wbuf[i];
        for (int s = 0; s < CCLIMBER_WAVEOUT_SAMPLES; s++) {
            int16_t v = a->muted ? 0 : a->ring[a->ring_rd];
            a->ring_rd = (a->ring_rd + 1u) & (CCLIMBER_RING_SAMPLES - 1u);
            dst[s * 2 + 0] = v;
            dst[s * 2 + 1] = v;
        }
        waveOutWrite(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
}

void cclimber_audio_save(const CclimberAudio *a, CclimberAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->ay = a->ay;
    out->ay.port_a_w = NULL;
    out->ay.port_b_w = NULL;
    out->ay.user = NULL;
    out->sample_addr = a->sample_addr;
    out->start_addr = a->start_addr;
    out->loop_addr = a->loop_addr;
    out->sample_rate = a->sample_rate;
    out->sample_volume = a->sample_volume;
    out->sample_trigger = a->sample_trigger;
    out->dac_level = a->dac_level;
    out->pcm_z80_accum = a->pcm_z80_accum;
    out->last_z80_cyc = a->last_z80_cyc;
    out->z80_sample_accum = a->z80_sample_accum;
    out->dc_x1 = a->dc_x1;
    out->dc_y1 = a->dc_y1;
    out->ay_writes = a->ay_writes;
    out->pcm_triggers = a->pcm_triggers;
}

void cclimber_audio_restore(CclimberAudio *a, const CclimberAudioSave *in) {
    a->ay = in->ay;
    attach_ay_callbacks(a);
    a->sample_addr = in->sample_addr;
    a->start_addr = in->start_addr;
    a->loop_addr = in->loop_addr;
    a->sample_rate = in->sample_rate;
    a->sample_volume = in->sample_volume;
    a->sample_trigger = in->sample_trigger;
    a->dac_level = in->dac_level;
    a->pcm_z80_accum = in->pcm_z80_accum;
    a->last_z80_cyc = in->last_z80_cyc;
    a->z80_sample_accum = in->z80_sample_accum;
    a->dc_x1 = in->dc_x1;
    a->dc_y1 = in->dc_y1;
    a->dc_r = exp(-2.0 * M_PI * 15.0 / (double)CCLIMBER_AUDIO_RATE);
    a->ay_writes = in->ay_writes;
    a->pcm_triggers = in->pcm_triggers;
    a->ring_rd = 0;
    a->ring_wr = 0;
}

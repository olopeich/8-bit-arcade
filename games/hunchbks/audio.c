#include "audio.h"
#include "z80_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Scramble/Hunchback sound clocks from MAME src/mame/galaxian/scramble.cpp:
 *   Main S2650 = 18,432,000 / 6 = 3,072,000 Hz
 *   Sound Z80  = 14,318,000 / 8 = 1,789,750 Hz
 *   2x AY-3-8910 = 14,318,000 / 8 = 1,789,750 Hz
 */
#define HUNCHBKS_MAIN_CLOCK_HZ  3072000.0
#define HUNCHBKS_SND_CLOCK_HZ   1789750.0
#define HUNCHBKS_AY_CLOCK_HZ    1789750u
#define HUNCHBKS_CYC_PER_SAMPLE (HUNCHBKS_SND_CLOCK_HZ / (double)HUNCHBKS_AUDIO_RATE)

/* Bi-quinary timer table from MAME src/mame/galaxian/scramble_a.cpp:47-50 */
static const uint8_t k_scramble_timer[10] = {
    0x00u, 0x10u, 0x20u, 0x30u, 0x40u, 0x90u, 0xA0u, 0xB0u, 0xA0u, 0xD0u
};

static HunchbksAudio *g_audio_ctx = NULL;

void hunchbks_audio_bind(HunchbksAudio *a) {
    g_audio_ctx = a;
}

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open sound ROM: %s\n", path);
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

static void emit_sample(HunchbksAudio *a, float raw) {
    /* 1st-order DC-blocking high-pass filter (~28 Hz at 44.1 kHz) */
    float y = raw - a->hp_prev_x + 0.996f * a->hp_prev_y;
    a->hp_prev_x = raw;
    a->hp_prev_y = y;

    /* Dual AY-3-8910 average in [-1, 1]; scale to int16 with headroom */
    float scaled = y * 32000.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < HUNCHBKS_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

static void catchup_ay(HunchbksAudio *a, uint64_t target_snd_cyc) {
    if (target_snd_cyc <= a->last_ay_snd_cyc) {
        return;
    }
    uint64_t ds = target_snd_cyc - a->last_ay_snd_cyc;
    a->last_ay_snd_cyc = target_snd_cyc;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = HUNCHBKS_CYC_PER_SAMPLE * spd * ratio;
    double eff_rate = (double)HUNCHBKS_AUDIO_RATE / (spd * ratio);

    a->sample_accum += (double)ds;
    while (a->sample_accum >= cyc_per_samp) {
        a->sample_accum -= cyc_per_samp;
        float s0 = ay8910_sample(&a->ay[0], eff_rate);
        float s1 = ay8910_sample(&a->ay[1], eff_rate);
        float mix = a->sys_mute ? 0.0f : (s0 + s1) * 0.5f;
        emit_sample(a, mix);
    }
}

static uint8_t ay2_port_a_r(void *user) {
    HunchbksAudio *a = (HunchbksAudio *)user;
    a->latch_reads++;
    return a->sound_latch;
}

static uint8_t ay2_port_b_r(void *user) {
    HunchbksAudio *a = (HunchbksAudio *)user;
    return k_scramble_timer[(a->snd_cpu.cycles / 512u) % 10u];
}

static uint8_t snd_hw_read(Z80CPU *c, uint16_t addr) {
    if (addr < 0x0800u) {
        return c->mem[addr];
    }
    if (addr >= 0x8000u && addr < 0x9000u) {
        return c->mem[0x8000u | (addr & 0x03FFu)];
    }
    return 0xFFu;
}

static void snd_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    if (addr >= 0x8000u && addr < 0x9000u) {
        c->mem[0x8000u | (addr & 0x03FFu)] = val;
    }
    /* 0x9000..0x9FFF: filter latch writes ignored (no RC filters instantiated) */
}

static uint8_t snd_port_read(Z80CPU *c, uint16_t port) {
    HunchbksAudio *a = (HunchbksAudio *)c->user;
    switch (port & 0xFFu) {
        case 0x20u: return ay8910_read_data(&a->ay[0]);
        case 0x80u: return ay8910_read_data(&a->ay[1]);
        default:    return 0xFFu;
    }
}

static void snd_port_write(Z80CPU *c, uint16_t port, uint8_t val) {
    HunchbksAudio *a = (HunchbksAudio *)c->user;
    switch (port & 0xFFu) {
        case 0x10u:
            ay8910_write_addr(&a->ay[0], val);
            break;
        case 0x20u:
            catchup_ay(a, c->cycles);
            ay8910_write_data(&a->ay[0], val);
            a->ay_writes++;
            break;
        case 0x40u:
            ay8910_write_addr(&a->ay[1], val);
            break;
        case 0x80u:
            catchup_ay(a, c->cycles);
            ay8910_write_data(&a->ay[1], val);
            a->ay_writes++;
            break;
        default:
            break;
    }
}

static void snd_attach(HunchbksAudio *a) {
    a->snd_cpu.user         = a;
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.port_read    = snd_port_read;
    a->snd_cpu.port_write   = snd_port_write;
    a->snd_cpu.ram_exec     = NULL;
    a->snd_cpu.missing_path = NULL;

    /* 0x0000..0x07FF ROM, 0x8000..0x83FF RAM (0x8400..0x8FFF mirrored via hw callbacks) */
    z80_set_pages(&a->snd_cpu, 0x0000u, 0x07FFu, Z80_PAGE_ROM);
    z80_set_pages(&a->snd_cpu, 0x0800u, 0x7FFFu, Z80_PAGE_HW);
    z80_set_pages(&a->snd_cpu, 0x8000u, 0x83FFu, Z80_PAGE_RAM);
    z80_set_pages(&a->snd_cpu, 0x8400u, 0xFFFFu, Z80_PAGE_HW);

    a->ay[0].port_a_r = NULL;
    a->ay[0].port_b_r = NULL;
    a->ay[0].port_a_w = NULL;
    a->ay[0].port_b_w = NULL;
    a->ay[0].user     = a;

    a->ay[1].port_a_r = ay2_port_a_r;
    a->ay[1].port_b_r = ay2_port_b_r;
    a->ay[1].port_a_w = NULL;
    a->ay[1].port_b_w = NULL;
    a->ay[1].user     = a;
}

int hunchbks_audio_load_roms(HunchbksAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "11d_snd.bin", a->snd_rom, sizeof(a->snd_rom))) {
        return 0;
    }
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    hunchbks_audio_reset(a);
    return 1;
}

void hunchbks_audio_reset(HunchbksAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->snd_rom, sizeof(a->snd_rom));
    z80_reset(&a->snd_cpu);
    snd_attach(a);

    ay8910_init(&a->ay[0], HUNCHBKS_AY_CLOCK_HZ);
    ay8910_init(&a->ay[1], HUNCHBKS_AY_CLOCK_HZ);
    a->ay[0].user     = a;
    a->ay[1].port_a_r = ay2_port_a_r;
    a->ay[1].port_b_r = ay2_port_b_r;
    a->ay[1].user     = a;

    a->sound_latch     = 0x00u;
    a->ppi1_b_prev     = 0x00u;
    a->sys_mute        = 0u;
    a->last_main_cyc   = 0u;
    a->last_ay_snd_cyc = 0u;
    a->sample_accum    = 0.0;
    a->hp_prev_x       = 0.0f;
    a->hp_prev_y       = 0.0f;
    a->pcm_count       = 0;
    a->drc_ratio       = 1.0;
    a->irq_triggers    = 0u;
    a->latch_reads     = 0u;
    a->ay_writes       = 0u;
    a->snd_missing     = 0u;
    a->samples_generated = 0u;
    a->peak_sample     = 0;
    hunchbks_audio_clear_buffers_ctx(a);
}

void hunchbks_audio_catchup_ctx(HunchbksAudio *a, uint64_t main_cyc) {
    if (!a || !a->enabled) {
        return;
    }
    if (main_cyc <= a->last_main_cyc) {
        return;
    }
    a->last_main_cyc = main_cyc;
    uint64_t target_snd = (uint64_t)((double)main_cyc * (HUNCHBKS_SND_CLOCK_HZ / HUNCHBKS_MAIN_CLOCK_HZ));

    if (a->snd_cpu.cycles < target_snd) {
        if (!a->snd_cpu.missing_hit) {
            hunchbks_sound_z80_run(&a->snd_cpu, target_snd);
            if (a->snd_cpu.missing_hit) {
                a->snd_missing++;
                fprintf(stderr, "[WARN] Hunchback (Scramble) sound Z80 missing PC=0x%04X from 0x%04X\n",
                        (unsigned)a->snd_cpu.missing_pc, (unsigned)a->snd_cpu.missing_from);
            }
        } else {
            a->snd_cpu.cycles = target_snd;
        }
        if (a->snd_cpu.cycles < target_snd) {
            a->snd_cpu.cycles = target_snd;
        }
    }

    catchup_ay(a, target_snd);
}

void hunchbks_audio_set_latch(HunchbksAudio *a, uint64_t main_cyc, uint8_t val) {
    if (!a) return;
    hunchbks_audio_catchup_ctx(a, main_cyc);
    a->sound_latch = val;
}

void hunchbks_audio_irq_trigger(HunchbksAudio *a, uint64_t main_cyc, uint8_t val) {
    if (!a) return;
    hunchbks_audio_catchup_ctx(a, main_cyc);
    /* Falling edge of PPI1 Port B bit 3 clocks Konami 7474 -> Z80 INT */
    if ((a->ppi1_b_prev & 0x08u) && !(val & 0x08u)) {
        a->snd_cpu.irq_pending = 1u;
        a->snd_cpu.irq_vec     = 0x0038u;
        a->irq_triggers++;
    }
    a->sys_mute    = (val & 0x10u) ? 1u : 0u;
    a->ppi1_b_prev = val;
}

void hunchbks_audio_save(const HunchbksAudio *a, HunchbksAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->af = a->snd_cpu.af; out->bc = a->snd_cpu.bc; out->de = a->snd_cpu.de; out->hl = a->snd_cpu.hl;
    out->af2 = a->snd_cpu.af2; out->bc2 = a->snd_cpu.bc2; out->de2 = a->snd_cpu.de2; out->hl2 = a->snd_cpu.hl2;
    out->ix = a->snd_cpu.ix; out->iy = a->snd_cpu.iy;
    out->sp = a->snd_cpu.sp; out->pc = a->snd_cpu.pc;
    out->i = a->snd_cpu.i; out->r = a->snd_cpu.r;
    out->iff1 = a->snd_cpu.iff1; out->iff2 = a->snd_cpu.iff2;
    out->im = a->snd_cpu.im; out->halted = a->snd_cpu.halted;
    out->nmi_pending = a->snd_cpu.nmi_pending;
    out->irq_pending = a->snd_cpu.irq_pending;
    out->ei_delay = a->snd_cpu.ei_delay;
    out->snd_cycles = a->snd_cpu.cycles;
    memcpy(out->ram, &a->snd_cpu.mem[0x8000], sizeof(out->ram));
    for (int i = 0; i < 2; i++) {
        out->ay[i] = a->ay[i];
        out->ay[i].port_a_r = NULL;
        out->ay[i].port_b_r = NULL;
        out->ay[i].port_a_w = NULL;
        out->ay[i].port_b_w = NULL;
        out->ay[i].user = NULL;
    }
    out->sound_latch     = a->sound_latch;
    out->ppi1_b_prev     = a->ppi1_b_prev;
    out->sys_mute        = a->sys_mute;
    out->last_main_cyc   = a->last_main_cyc;
    out->last_ay_snd_cyc = a->last_ay_snd_cyc;
    out->sample_accum    = a->sample_accum;
    out->hp_prev_x       = a->hp_prev_x;
    out->hp_prev_y       = a->hp_prev_y;
}

void hunchbks_audio_restore(HunchbksAudio *a, const HunchbksAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->snd_rom, sizeof(a->snd_rom));
    memcpy(&a->snd_cpu.mem[0x8000], in->ram, sizeof(in->ram));
    a->snd_cpu.af = in->af; a->snd_cpu.bc = in->bc; a->snd_cpu.de = in->de; a->snd_cpu.hl = in->hl;
    a->snd_cpu.af2 = in->af2; a->snd_cpu.bc2 = in->bc2; a->snd_cpu.de2 = in->de2; a->snd_cpu.hl2 = in->hl2;
    a->snd_cpu.ix = in->ix; a->snd_cpu.iy = in->iy;
    a->snd_cpu.sp = in->sp; a->snd_cpu.pc = in->pc;
    a->snd_cpu.i = in->i; a->snd_cpu.r = in->r;
    a->snd_cpu.iff1 = in->iff1; a->snd_cpu.iff2 = in->iff2;
    a->snd_cpu.im = in->im; a->snd_cpu.halted = in->halted;
    a->snd_cpu.nmi_pending = in->nmi_pending;
    a->snd_cpu.irq_pending = in->irq_pending;
    a->snd_cpu.ei_delay = in->ei_delay;
    a->snd_cpu.cycles = in->snd_cycles;

    for (int i = 0; i < 2; i++) {
        a->ay[i] = in->ay[i];
    }
    snd_attach(a);

    a->sound_latch     = in->sound_latch;
    a->ppi1_b_prev     = in->ppi1_b_prev;
    a->sys_mute        = in->sys_mute;
    a->last_main_cyc   = in->last_main_cyc;
    a->last_ay_snd_cyc = in->last_ay_snd_cyc;
    a->sample_accum    = in->sample_accum;
    a->hp_prev_x       = in->hp_prev_x;
    a->hp_prev_y       = in->hp_prev_y;
    a->pcm_count       = 0;
    a->drc_ratio       = 1.0;
    hunchbks_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int hunchbks_audio_open_waveout(HunchbksAudio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = HUNCHBKS_AUDIO_RATE;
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
    for (int i = 0; i < HUNCHBKS_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(HUNCHBKS_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void hunchbks_audio_close_waveout(HunchbksAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < HUNCHBKS_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void hunchbks_audio_clear_buffers_ctx(HunchbksAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < HUNCHBKS_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void hunchbks_audio_submit_ctx(HunchbksAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < HUNCHBKS_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % HUNCHBKS_WAVEOUT_BUFS;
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
        int chunk = (remain > HUNCHBKS_WAVEOUT_SAMPLES) ? HUNCHBKS_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % HUNCHBKS_WAVEOUT_BUFS;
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
int  hunchbks_audio_open_waveout(HunchbksAudio *a) { (void)a; return 0; }
void hunchbks_audio_close_waveout(HunchbksAudio *a) { (void)a; }
void hunchbks_audio_clear_buffers_ctx(HunchbksAudio *a) { a->pcm_count = 0; }
void hunchbks_audio_submit_ctx(HunchbksAudio *a) { a->pcm_count = 0; }
#endif

/* Driver-level global wrappers */
int  hunchbks_audio_open(void)            { return g_audio_ctx ? hunchbks_audio_open_waveout(g_audio_ctx) : 0; }
void hunchbks_audio_close(void)           { if (g_audio_ctx) hunchbks_audio_close_waveout(g_audio_ctx); }
void hunchbks_audio_set_muted(int muted)  { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  hunchbks_audio_is_muted(void)        { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void hunchbks_audio_clear_buffers(void)   { if (g_audio_ctx) hunchbks_audio_clear_buffers_ctx(g_audio_ctx); }
void hunchbks_audio_catchup(uint64_t cyc) { if (g_audio_ctx) hunchbks_audio_catchup_ctx(g_audio_ctx, cyc); }
void hunchbks_audio_submit(void)          { if (g_audio_ctx) hunchbks_audio_submit_ctx(g_audio_ctx); }
void hunchbks_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

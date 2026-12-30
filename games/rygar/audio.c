#include "audio.h"
#include "z80_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Rygar (Tecmo 1986) audio clocks from MAME tecmo.cpp:1185-1225:
 *   Main Z80B  = 24 MHz / 4 = 6.000 MHz
 *   Sound Z80A = 4.000 MHz (ratio 2/3 of main clock)
 *   YM3526     = 4.000 MHz (internal rate = 4M / 72 = 55,555.56 Hz => 108.0 main cyc/tick)
 *   MSM5205    = 400 kHz, S48_4B (prescaler 48 => 8,333.33 Hz => 720.0 main cyc/tick)
 */
#define RYGAR_MAIN_CLOCK_HZ   6000000.0
#define RYGAR_SND_CLOCK_HZ    4000000.0
#define RYGAR_YM_CLOCK_HZ     4000000u
#define RYGAR_SND_RATIO       (RYGAR_SND_CLOCK_HZ / RYGAR_MAIN_CLOCK_HZ)
#define RYGAR_CYC_PER_YM      108.0
#define RYGAR_CYC_PER_VCK     720.0
#define RYGAR_CYC_PER_SAMPLE  (RYGAR_MAIN_CLOCK_HZ / (double)RYGAR_AUDIO_RATE)

static RygarAudio *g_audio_ctx = NULL;

void rygar_audio_bind(RygarAudio *a) {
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

static void emit_sample(RygarAudio *a, float raw) {
    /* 1st-order DC-blocking HPF (~20 Hz at 44.1 kHz) */
    float y = raw - a->hp_prev_x + 0.997f * a->hp_prev_y;
    a->hp_prev_x = raw;
    a->hp_prev_y = y;

    float scaled = y * 22000.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < RYGAR_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

static void update_ym_irq(RygarAudio *a) {
    uint8_t active = ym3526_irq_active(&a->ym) ? 1u : 0u;
    if (active && !a->prev_irq) {
        a->snd_irqs++;
    }
    a->prev_irq = active;
    a->snd_cpu.irq_vec = 0x0038u;
    a->snd_cpu.irq_pending = active;
}

static void adpcm_vck_tick(RygarAudio *a) {
    if (!a->adpcm_enabled) {
        return;
    }
    uint8_t data = a->adpcm_rom[a->adpcm_pos % sizeof(a->adpcm_rom)];
    if (a->adpcm_toggle) {
        msm5205_data_w(&a->msm, (uint8_t)(data & 0x0Fu));
        msm5205_step_adpcm(&a->msm);
        a->adpcm_steps++;

        uint8_t hi = (uint8_t)(a->adpcm_pos >> 8);
        a->adpcm_pos++;
        if ((a->adpcm_pos & 0xFFu) == 0u && hi == a->adpcm_end) {
            a->adpcm_enabled = 0u;
            msm5205_reset_w(&a->msm, 1u);
        }
    } else {
        msm5205_data_w(&a->msm, (uint8_t)(data >> 4));
        msm5205_step_adpcm(&a->msm);
        a->adpcm_steps++;
    }
    a->adpcm_toggle ^= 1u;
}

static uint8_t snd_hw_read(Z80CPU *c, uint16_t addr) {
    RygarAudio *a = (RygarAudio *)c->user;
    if (addr == 0xC000u) {
        return a->sound_latch;
    }
    return 0xFFu;
}

static void snd_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    RygarAudio *a = (RygarAudio *)c->user;
    if (addr == 0x8000u) {
        ym3526_write_addr(&a->ym, val);
    } else if (addr == 0x8001u) {
        ym3526_write_data(&a->ym, val);
        a->ym_writes++;
        update_ym_irq(a);
    } else if (addr == 0xC000u) {
        /* adpcm_start_w (MAME tecmo.cpp:399-405) */
        a->adpcm_pos = (uint16_t)((uint16_t)val << 8);
        a->adpcm_toggle = 0u;
        a->adpcm_enabled = 1u;
        msm5205_reset_w(&a->msm, 0u);
        a->adpcm_starts++;
    } else if (addr == 0xD000u) {
        /* adpcm_end_w */
        a->adpcm_end = val;
    } else if (addr == 0xE000u) {
        /* adpcm_vol_w (4-bit gain: val & 15) */
        a->adpcm_vol = (uint8_t)(val & 0x0Fu);
    } else if (addr == 0xF000u) {
        /* soundlatch.acknowledge_w */
        a->latch_pending = 0u;
        a->snd_cpu.nmi_pending = 0u;
    }
}

static void snd_attach(RygarAudio *a) {
    a->snd_cpu.user         = a;
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.port_read    = NULL;
    a->snd_cpu.port_write   = NULL;
    a->snd_cpu.ram_exec     = NULL;
    a->snd_cpu.missing_path = NULL;

    /* MAME tecmo.cpp rygar_sound_map */
    memset(a->snd_cpu.page_flags, Z80_PAGE_HW, sizeof(a->snd_cpu.page_flags));
    z80_set_pages(&a->snd_cpu, 0x0000u, 0x3FFFu, Z80_PAGE_ROM);
    z80_set_pages(&a->snd_cpu, 0x4000u, 0x47FFu, Z80_PAGE_RAM);
}

int rygar_audio_load_roms(RygarAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "cpu_4h.bin", a->rom, sizeof(a->rom))) return 0;
    if (!load_exact(rom_dir, "cpu_1f.bin", a->adpcm_rom, sizeof(a->adpcm_rom))) return 0;
    msm5205_init_tables();
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    a->drc_ratio = 1.0;
    rygar_audio_reset(a);
    return 1;
}

void rygar_audio_reset(RygarAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->rom, sizeof(a->rom));
    z80_reset(&a->snd_cpu);
    a->snd_cpu.im = 1u;
    a->snd_cpu.irq_vec = 0x0038u;
    snd_attach(a);

    ym3526_init(&a->ym, RYGAR_YM_CLOCK_HZ);
    msm5205_reset(&a->msm);
    msm5205_playmode_w(&a->msm, 0x05u); /* S48_4B: prescaler 48, 4-bit ADPCM */
    msm5205_reset_w(&a->msm, 1u);

    a->sound_latch = 0u;
    a->latch_pending = 0u;
    a->prev_irq = 0u;
    a->adpcm_end = 0u;
    a->adpcm_pos = 0u;
    a->adpcm_toggle = 0u;
    a->adpcm_enabled = 0u;
    a->adpcm_vol = 15u;

    a->last_main_cycles = 0u;
    a->next_ym_cyc = RYGAR_CYC_PER_YM;
    a->next_vck_cyc = RYGAR_CYC_PER_VCK;
    a->next_sample_cyc = RYGAR_CYC_PER_SAMPLE;
    a->ym_last = 0;
    a->hp_prev_x = 0.0f;
    a->hp_prev_y = 0.0f;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;

    a->snd_nmis = 0u;
    a->snd_irqs = 0u;
    a->ym_writes = 0u;
    a->adpcm_starts = 0u;
    a->adpcm_steps = 0u;
    a->snd_missing = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;
    rygar_audio_clear_buffers_ctx(a);
}

static void run_snd_to(RygarAudio *a, uint64_t target_snd) {
    if (!a->snd_cpu.missing_hit && a->snd_cpu.cycles < target_snd) {
        rygar_sound_z80_run(&a->snd_cpu, target_snd);
        if (a->snd_cpu.missing_hit) {
            a->snd_missing++;
            fprintf(stderr, "[WARN] Rygar sound Z80 missing PC=0x%04X from 0x%04X\n",
                    a->snd_cpu.missing_pc, a->snd_cpu.missing_from);
        }
    }
    if (a->snd_cpu.cycles < target_snd) {
        a->snd_cpu.cycles = target_snd;
    }
}

void rygar_audio_catchup_ctx(RygarAudio *a, uint64_t main_cycles) {
    if (!a || !a->enabled || main_cycles <= a->last_main_cycles) {
        return;
    }
    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = RYGAR_CYC_PER_SAMPLE * spd * ratio;

    while (a->last_main_cycles < main_cycles) {
        double next_ev = (double)main_cycles;
        if (a->next_ym_cyc < next_ev)     next_ev = a->next_ym_cyc;
        if (a->next_vck_cyc < next_ev)    next_ev = a->next_vck_cyc;
        if (a->next_sample_cyc < next_ev) next_ev = a->next_sample_cyc;
        uint64_t target = (uint64_t)next_ev;
        if (target <= a->last_main_cycles) {
            target = a->last_main_cycles + 1u;
        }
        if (target > main_cycles) {
            target = main_cycles;
        }

        uint64_t target_snd = (uint64_t)((double)target * RYGAR_SND_RATIO);
        run_snd_to(a, target_snd);
        a->last_main_cycles = target;

        if ((double)target >= a->next_ym_cyc) {
            a->ym_last = ym3526_step_sample(&a->ym);
            update_ym_irq(a);
            a->next_ym_cyc += RYGAR_CYC_PER_YM;
        }
        if ((double)target >= a->next_vck_cyc) {
            adpcm_vck_tick(a);
            a->next_vck_cyc += RYGAR_CYC_PER_VCK;
        }
        if ((double)target >= a->next_sample_cyc) {
            float ym_s = (float)a->ym_last / 32768.0f;
            float msm_gain = ((float)a->adpcm_vol / 15.0f) * 0.50f;
            float msm_s = msm5205_output(&a->msm) * msm_gain;
            emit_sample(a, ym_s + msm_s);
            a->next_sample_cyc += cyc_per_samp;
        }
    }
}

void rygar_audio_latch_w(RygarAudio *a, uint64_t main_cycles, uint8_t val) {
    if (!a) return;
    rygar_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
    a->latch_pending = 1u;
    a->snd_cpu.nmi_pending = 1u;
    a->snd_nmis++;
}

void rygar_audio_save(const RygarAudio *a, RygarAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->af = a->snd_cpu.af; out->bc = a->snd_cpu.bc; out->de = a->snd_cpu.de; out->hl = a->snd_cpu.hl;
    out->af2 = a->snd_cpu.af2; out->bc2 = a->snd_cpu.bc2; out->de2 = a->snd_cpu.de2; out->hl2 = a->snd_cpu.hl2;
    out->ix = a->snd_cpu.ix; out->iy = a->snd_cpu.iy;
    out->sp = a->snd_cpu.sp; out->pc = a->snd_cpu.pc;
    out->i = a->snd_cpu.i; out->r = a->snd_cpu.r;
    out->iff1 = a->snd_cpu.iff1; out->iff2 = a->snd_cpu.iff2;
    out->im = a->snd_cpu.im; out->halted = a->snd_cpu.halted;
    out->irq_pending = a->snd_cpu.irq_pending;
    out->nmi_pending = a->snd_cpu.nmi_pending;
    out->ei_delay = a->snd_cpu.ei_delay;
    out->snd_cycles = a->snd_cpu.cycles;
    memcpy(out->ram, &a->snd_cpu.mem[0x4000], sizeof(out->ram));
    out->ym = a->ym;
    out->msm = a->msm;
    out->sound_latch = a->sound_latch;
    out->latch_pending = a->latch_pending;
    out->prev_irq = a->prev_irq;
    out->adpcm_end = a->adpcm_end;
    out->adpcm_pos = a->adpcm_pos;
    out->adpcm_toggle = a->adpcm_toggle;
    out->adpcm_enabled = a->adpcm_enabled;
    out->adpcm_vol = a->adpcm_vol;
    out->last_main_cycles = a->last_main_cycles;
    out->next_ym_cyc = a->next_ym_cyc;
    out->next_vck_cyc = a->next_vck_cyc;
    out->next_sample_cyc = a->next_sample_cyc;
    out->ym_last = a->ym_last;
    out->hp_prev_x = a->hp_prev_x;
    out->hp_prev_y = a->hp_prev_y;
}

void rygar_audio_restore(RygarAudio *a, const RygarAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->rom, sizeof(a->rom));
    memcpy(&a->snd_cpu.mem[0x4000], in->ram, sizeof(in->ram));
    a->snd_cpu.af = in->af; a->snd_cpu.bc = in->bc; a->snd_cpu.de = in->de; a->snd_cpu.hl = in->hl;
    a->snd_cpu.af2 = in->af2; a->snd_cpu.bc2 = in->bc2; a->snd_cpu.de2 = in->de2; a->snd_cpu.hl2 = in->hl2;
    a->snd_cpu.ix = in->ix; a->snd_cpu.iy = in->iy;
    a->snd_cpu.sp = in->sp; a->snd_cpu.pc = in->pc;
    a->snd_cpu.i = in->i; a->snd_cpu.r = in->r;
    a->snd_cpu.iff1 = in->iff1; a->snd_cpu.iff2 = in->iff2;
    a->snd_cpu.im = in->im; a->snd_cpu.halted = in->halted;
    a->snd_cpu.irq_pending = in->irq_pending;
    a->snd_cpu.nmi_pending = in->nmi_pending;
    a->snd_cpu.ei_delay = in->ei_delay;
    a->snd_cpu.irq_vec = 0x0038u;
    a->snd_cpu.cycles = in->snd_cycles;
    snd_attach(a);

    a->ym = in->ym;
    a->msm = in->msm;
    a->sound_latch = in->sound_latch;
    a->latch_pending = in->latch_pending;
    a->prev_irq = in->prev_irq;
    a->adpcm_end = in->adpcm_end;
    a->adpcm_pos = in->adpcm_pos;
    a->adpcm_toggle = in->adpcm_toggle;
    a->adpcm_enabled = in->adpcm_enabled;
    a->adpcm_vol = in->adpcm_vol;
    a->last_main_cycles = in->last_main_cycles;
    a->next_ym_cyc = in->next_ym_cyc;
    a->next_vck_cyc = in->next_vck_cyc;
    a->next_sample_cyc = in->next_sample_cyc;
    a->ym_last = in->ym_last;
    a->hp_prev_x = in->hp_prev_x;
    a->hp_prev_y = in->hp_prev_y;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    rygar_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int rygar_audio_open_waveout(RygarAudio *a) {
    if (a->waveout_open) return 1;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = RYGAR_AUDIO_RATE;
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
    for (int i = 0; i < RYGAR_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(RYGAR_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void rygar_audio_close_waveout(RygarAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < RYGAR_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void rygar_audio_clear_buffers_ctx(RygarAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < RYGAR_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void rygar_audio_submit_ctx(RygarAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < RYGAR_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % RYGAR_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > RYGAR_WAVEOUT_SAMPLES) ? RYGAR_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % RYGAR_WAVEOUT_BUFS;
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
int  rygar_audio_open_waveout(RygarAudio *a) { (void)a; return 0; }
void rygar_audio_close_waveout(RygarAudio *a) { (void)a; }
void rygar_audio_clear_buffers_ctx(RygarAudio *a) { a->pcm_count = 0; }
void rygar_audio_submit_ctx(RygarAudio *a) { a->pcm_count = 0; }
#endif

int  rygar_audio_open(void)               { return g_audio_ctx ? rygar_audio_open_waveout(g_audio_ctx) : 0; }
void rygar_audio_close(void)              { if (g_audio_ctx) rygar_audio_close_waveout(g_audio_ctx); }
void rygar_audio_set_muted(int muted)     { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  rygar_audio_is_muted(void)           { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void rygar_audio_clear_buffers(void)      { if (g_audio_ctx) rygar_audio_clear_buffers_ctx(g_audio_ctx); }
void rygar_audio_catchup(uint64_t cyc)    { if (g_audio_ctx) rygar_audio_catchup_ctx(g_audio_ctx, cyc); }
void rygar_audio_submit(void)             { if (g_audio_ctx) rygar_audio_submit_ctx(g_audio_ctx); }
void rygar_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

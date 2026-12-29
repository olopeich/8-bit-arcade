#include "audio.h"
#include "z80_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Hyper Dyne Side Arms clocks from MAME capcom/sidearms.cpp:
 *   Main Z80  = 16 MHz / 2 = 8.0 MHz
 *   Sound Z80 = 16 MHz / 4 = 4.0 MHz
 *   YM2203 x2 = 16 MHz / 4 = 4.0 MHz each (MMIO 0xF000..0xF001, 0xF002..0xF003)
 *   YM2203 #1 Timer IRQ drives Sound Z80 IM 1 (0x0038)
 */
#define SIDEARMS_MAIN_CLOCK_HZ   8000000.0
#define SIDEARMS_SND_CLOCK_HZ    4000000.0
#define SIDEARMS_YM_CLOCK_HZ     4000000.0
#define SIDEARMS_MAIN_PER_SAMPLE (SIDEARMS_MAIN_CLOCK_HZ / (double)SIDEARMS_AUDIO_RATE)
#define SIDEARMS_SND_RATIO       (SIDEARMS_SND_CLOCK_HZ / SIDEARMS_MAIN_CLOCK_HZ)

static SidearmsAudio *g_audio_ctx = NULL;

void sidearms_audio_bind(SidearmsAudio *a) {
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

static void emit_sample(SidearmsAudio *a, float raw) {
    /* 1st-order DC-blocking HPF (~20 Hz at 44.1 kHz) */
    float y = raw - a->hp_prev_x + 0.997f * a->hp_prev_y;
    a->hp_prev_x = raw;
    a->hp_prev_y = y;

    float scaled = y * 32768.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < SIDEARMS_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

static void update_ym1_irq(SidearmsAudio *a) {
    uint8_t active = ym2203_irq_active(&a->ym[0]) ? 1u : 0u;
    if (active && !a->prev_irq) {
        a->snd_irqs++;
    }
    a->prev_irq = active;
    a->snd_cpu.irq_vec = 0x0038u;
    a->snd_cpu.irq_pending = active;
}

static uint8_t snd_hw_read(Z80CPU *c, uint16_t addr) {
    SidearmsAudio *a = (SidearmsAudio *)c->user;
    if (addr == 0xD000u) {
        return a->sound_latch;
    }
    if (addr == 0xF000u || addr == 0xF001u) {
        return ym2203_read(&a->ym[0], (uint8_t)(addr & 1u));
    }
    if (addr == 0xF002u || addr == 0xF003u) {
        return ym2203_read(&a->ym[1], (uint8_t)(addr & 1u));
    }
    return 0xFFu;
}

static void snd_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    SidearmsAudio *a = (SidearmsAudio *)c->user;
    if (addr == 0xF000u || addr == 0xF001u) {
        ym2203_write(&a->ym[0], (uint8_t)(addr & 1u), val);
        update_ym1_irq(a);
    } else if (addr == 0xF002u || addr == 0xF003u) {
        ym2203_write(&a->ym[1], (uint8_t)(addr & 1u), val);
    }
}

static void snd_attach(SidearmsAudio *a) {
    a->snd_cpu.user         = a;
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.port_read    = NULL;
    a->snd_cpu.port_write   = NULL;
    a->snd_cpu.ram_exec     = NULL;
    a->snd_cpu.missing_path = NULL;

    /* MAME sidearms.cpp sidearms_sound_map */
    memset(a->snd_cpu.page_flags, Z80_PAGE_HW, sizeof(a->snd_cpu.page_flags));
    z80_set_pages(&a->snd_cpu, 0x0000u, 0x7FFFu, Z80_PAGE_ROM);
    z80_set_pages(&a->snd_cpu, 0xC000u, 0xC7FFu, Z80_PAGE_RAM);
}

int sidearms_audio_load_roms(SidearmsAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "a_04k.rom", a->rom, sizeof(a->rom))) {
        return 0;
    }
    ym2203_init_tables();
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    a->drc_ratio = 1.0;
    sidearms_audio_reset(a);
    return 1;
}

void sidearms_audio_reset(SidearmsAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->rom, sizeof(a->rom));
    z80_reset(&a->snd_cpu);
    a->snd_cpu.im = 1u;
    a->snd_cpu.irq_vec = 0x0038u;
    snd_attach(a);

    ym2203_reset(&a->ym[0]);
    ym2203_reset(&a->ym[1]);

    a->sound_latch = 0xFFu;
    a->prev_irq = 0u;
    a->last_main_cycles = 0u;
    a->next_sample_cyc = SIDEARMS_MAIN_PER_SAMPLE;
    a->hp_prev_x = 0.0f;
    a->hp_prev_y = 0.0f;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    a->snd_irqs = 0u;
    a->snd_missing = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;
    sidearms_audio_clear_buffers_ctx(a);
}

static void run_snd_to(SidearmsAudio *a, uint64_t target_snd) {
    if (!a->snd_cpu.missing_hit && a->snd_cpu.cycles < target_snd) {
        sidearms_sound_z80_run(&a->snd_cpu, target_snd);
        if (a->snd_cpu.missing_hit) {
            a->snd_missing++;
            fprintf(stderr, "[WARN] Side Arms sound Z80 missing PC=0x%04X from 0x%04X\n",
                    a->snd_cpu.missing_pc, a->snd_cpu.missing_from);
        }
    }
    if (a->snd_cpu.cycles < target_snd) {
        a->snd_cpu.cycles = target_snd;
    }
}

void sidearms_audio_catchup_ctx(SidearmsAudio *a, uint64_t main_cycles) {
    if (!a || !a->enabled) {
        return;
    }
    if (main_cycles <= a->last_main_cycles) {
        return;
    }
    a->last_main_cycles = main_cycles;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double main_per_samp = SIDEARMS_MAIN_PER_SAMPLE * spd * ratio;
    double eff_out_rate = (double)SIDEARMS_AUDIO_RATE / ratio;

    while (a->next_sample_cyc <= (double)main_cycles) {
        uint64_t target_snd = (uint64_t)(a->next_sample_cyc * SIDEARMS_SND_RATIO);
        run_snd_to(a, target_snd);

        float s0 = ym2203_render_sample(&a->ym[0], SIDEARMS_YM_CLOCK_HZ, eff_out_rate);
        float s1 = ym2203_render_sample(&a->ym[1], SIDEARMS_YM_CLOCK_HZ, eff_out_rate);
        update_ym1_irq(a);
        emit_sample(a, s0 + s1);

        a->next_sample_cyc += main_per_samp;
    }

    run_snd_to(a, (uint64_t)((double)main_cycles * SIDEARMS_SND_RATIO));
}

void sidearms_audio_latch_w(SidearmsAudio *a, uint64_t main_cycles, uint8_t val) {
    if (!a) return;
    sidearms_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
}

void sidearms_audio_pulse_reset(SidearmsAudio *a, uint64_t main_cycles) {
    if (!a) return;
    sidearms_audio_catchup_ctx(a, main_cycles);
    uint64_t cur_cyc = a->snd_cpu.cycles;
    z80_reset(&a->snd_cpu);
    a->snd_cpu.cycles = cur_cyc;
    a->snd_cpu.im = 1u;
    a->snd_cpu.irq_vec = 0x0038u;
    a->snd_cpu.missing_hit = 0u;
    a->snd_cpu.stop = 0u;
    a->prev_irq = 0u;
    ym2203_reset(&a->ym[0]);
    ym2203_reset(&a->ym[1]);
}

void sidearms_audio_save(const SidearmsAudio *a, SidearmsAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->af = a->snd_cpu.af; out->bc = a->snd_cpu.bc; out->de = a->snd_cpu.de; out->hl = a->snd_cpu.hl;
    out->af2 = a->snd_cpu.af2; out->bc2 = a->snd_cpu.bc2; out->de2 = a->snd_cpu.de2; out->hl2 = a->snd_cpu.hl2;
    out->ix = a->snd_cpu.ix; out->iy = a->snd_cpu.iy;
    out->sp = a->snd_cpu.sp; out->pc = a->snd_cpu.pc;
    out->i = a->snd_cpu.i; out->r = a->snd_cpu.r;
    out->iff1 = a->snd_cpu.iff1; out->iff2 = a->snd_cpu.iff2;
    out->im = a->snd_cpu.im; out->halted = a->snd_cpu.halted;
    out->irq_pending = a->snd_cpu.irq_pending; out->ei_delay = a->snd_cpu.ei_delay;
    out->snd_cycles = a->snd_cpu.cycles;
    memcpy(out->ram, &a->snd_cpu.mem[0xC000], sizeof(out->ram));
    out->ym[0] = a->ym[0];
    out->ym[1] = a->ym[1];
    out->sound_latch = a->sound_latch;
    out->prev_irq = a->prev_irq;
    out->last_main_cycles = a->last_main_cycles;
    out->next_sample_cyc = a->next_sample_cyc;
    out->hp_prev_x = a->hp_prev_x;
    out->hp_prev_y = a->hp_prev_y;
}

void sidearms_audio_restore(SidearmsAudio *a, const SidearmsAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->rom, sizeof(a->rom));
    memcpy(&a->snd_cpu.mem[0xC000], in->ram, sizeof(in->ram));
    a->snd_cpu.af = in->af; a->snd_cpu.bc = in->bc; a->snd_cpu.de = in->de; a->snd_cpu.hl = in->hl;
    a->snd_cpu.af2 = in->af2; a->snd_cpu.bc2 = in->bc2; a->snd_cpu.de2 = in->de2; a->snd_cpu.hl2 = in->hl2;
    a->snd_cpu.ix = in->ix; a->snd_cpu.iy = in->iy;
    a->snd_cpu.sp = in->sp; a->snd_cpu.pc = in->pc;
    a->snd_cpu.i = in->i; a->snd_cpu.r = in->r;
    a->snd_cpu.iff1 = in->iff1; a->snd_cpu.iff2 = in->iff2;
    a->snd_cpu.im = in->im; a->snd_cpu.halted = in->halted;
    a->snd_cpu.irq_pending = in->irq_pending; a->snd_cpu.ei_delay = in->ei_delay;
    a->snd_cpu.irq_vec = 0x0038u;
    a->snd_cpu.cycles = in->snd_cycles;
    snd_attach(a);

    a->ym[0] = in->ym[0];
    a->ym[1] = in->ym[1];
    a->sound_latch = in->sound_latch;
    a->prev_irq = in->prev_irq;
    a->last_main_cycles = in->last_main_cycles;
    a->next_sample_cyc = in->next_sample_cyc;
    a->hp_prev_x = in->hp_prev_x;
    a->hp_prev_y = in->hp_prev_y;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    sidearms_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int sidearms_audio_open_waveout(SidearmsAudio *a) {
    if (a->waveout_open) return 1;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = SIDEARMS_AUDIO_RATE;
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
    for (int i = 0; i < SIDEARMS_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(SIDEARMS_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void sidearms_audio_close_waveout(SidearmsAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < SIDEARMS_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void sidearms_audio_clear_buffers_ctx(SidearmsAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < SIDEARMS_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void sidearms_audio_submit_ctx(SidearmsAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < SIDEARMS_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % SIDEARMS_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > SIDEARMS_WAVEOUT_SAMPLES) ? SIDEARMS_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % SIDEARMS_WAVEOUT_BUFS;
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
int  sidearms_audio_open_waveout(SidearmsAudio *a) { (void)a; return 0; }
void sidearms_audio_close_waveout(SidearmsAudio *a) { (void)a; }
void sidearms_audio_clear_buffers_ctx(SidearmsAudio *a) { a->pcm_count = 0; }
void sidearms_audio_submit_ctx(SidearmsAudio *a) { a->pcm_count = 0; }
#endif

int  sidearms_audio_open(void)               { return g_audio_ctx ? sidearms_audio_open_waveout(g_audio_ctx) : 0; }
void sidearms_audio_close(void)              { if (g_audio_ctx) sidearms_audio_close_waveout(g_audio_ctx); }
void sidearms_audio_set_muted(int muted)     { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  sidearms_audio_is_muted(void)           { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void sidearms_audio_clear_buffers(void)      { if (g_audio_ctx) sidearms_audio_clear_buffers_ctx(g_audio_ctx); }
void sidearms_audio_catchup(uint64_t cyc)    { if (g_audio_ctx) sidearms_audio_catchup_ctx(g_audio_ctx, cyc); }
void sidearms_audio_submit(void)             { if (g_audio_ctx) sidearms_audio_submit_ctx(g_audio_ctx); }
void sidearms_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

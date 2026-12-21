#include "audio.h"
#include "z80_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact GnG clocks from MAME gng.cpp:575-617:
 *   MC6809 E-clock = 1.5 MHz
 *   Sound Z80      = 3.0 MHz  (exact 2x maincpu E-clock)
 *   Sound IRQ      = 240 Hz   (every 12,500 Z80 cycles)
 *   YM2203 x 2     = 1.5 MHz each
 */
#define GNG_Z80_CLOCK_HZ     3000000.0
#define GNG_YM_CLOCK_HZ      1500000.0
#define GNG_SND_IRQ_PERIOD   12500u
#define GNG_Z80_PER_SAMPLE   (GNG_Z80_CLOCK_HZ / (double)GNG_AUDIO_RATE)

static GngAudio *g_audio_ctx = NULL;

void gng_audio_bind(GngAudio *a) {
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

static void emit_sample(GngAudio *a, float raw) {
    /* 1st-order DC-blocking high-pass filter (~20 Hz at 44.1 kHz) removes SSG unipolar DC */
    float y = raw - a->hp_prev_x + 0.997f * a->hp_prev_y;
    a->hp_prev_x = raw;
    a->hp_prev_y = y;

    /* Scale into signed 16-bit PCM matching MAME 1.0 -> 32768 speaker output */
    float scaled = y * 32768.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < GNG_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

static void catchup_ym(GngAudio *a, uint64_t target_z80_cyc) {
    if (target_z80_cyc <= a->last_ym_z80_cyc) {
        return;
    }
    uint64_t dz = target_z80_cyc - a->last_ym_z80_cyc;
    a->last_ym_z80_cyc = target_z80_cyc;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double z80_per_samp = GNG_Z80_PER_SAMPLE * spd * ratio;
    double eff_out_rate = (double)GNG_AUDIO_RATE / ratio;

    a->sample_accum += (double)dz;
    while (a->sample_accum >= z80_per_samp) {
        a->sample_accum -= z80_per_samp;
        if (a->reset_asserted) {
            emit_sample(a, 0.0f);
        } else {
            float s0 = ym2203_render_sample(&a->ym[0], GNG_YM_CLOCK_HZ, eff_out_rate);
            float s1 = ym2203_render_sample(&a->ym[1], GNG_YM_CLOCK_HZ, eff_out_rate);
            emit_sample(a, s0 + s1);
        }
    }
}

static uint8_t snd_hw_read(Z80CPU *c, uint16_t addr) {
    GngAudio *a = (GngAudio *)c->user;
    if (addr == 0xC800u) {
        return a->sound_latch;
    }
    if (addr == 0xE000u || addr == 0xE001u) {
        return ym2203_read(&a->ym[0], (uint8_t)(addr & 1u));
    }
    if (addr == 0xE002u || addr == 0xE003u) {
        return ym2203_read(&a->ym[1], (uint8_t)(addr & 1u));
    }
    return 0xFFu;
}

static void snd_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    GngAudio *a = (GngAudio *)c->user;
    if (addr >= 0xE000u && addr <= 0xE003u) {
        catchup_ym(a, c->cycles);
        int chip = (addr >= 0xE002u) ? 1 : 0;
        ym2203_write(&a->ym[chip], (uint8_t)(addr & 1u), val);
    }
}

static void snd_attach(GngAudio *a) {
    a->snd_cpu.user         = a;
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.port_read    = NULL;
    a->snd_cpu.port_write   = NULL;
    a->snd_cpu.ram_exec     = NULL;
    a->snd_cpu.missing_path = NULL;

    /* MAME gng.cpp:308-315 sound_map */
    z80_set_pages(&a->snd_cpu, 0x0000u, 0x7FFFu, Z80_PAGE_ROM);
    z80_set_pages(&a->snd_cpu, 0x8000u, 0xBFFFu, Z80_PAGE_HW);
    z80_set_pages(&a->snd_cpu, 0xC000u, 0xC7FFu, Z80_PAGE_RAM);
    z80_set_pages(&a->snd_cpu, 0xC800u, 0xFFFFu, Z80_PAGE_HW);
}

int gng_audio_load_roms(GngAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "gg2.bin", a->rom, sizeof(a->rom))) {
        return 0;
    }
    ym2203_init_tables();
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    gng_audio_reset(a);
    return 1;
}

void gng_audio_reset(GngAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->rom, sizeof(a->rom));
    z80_reset(&a->snd_cpu);
    a->snd_cpu.im = 1u;
    snd_attach(a);

    ym2203_reset(&a->ym[0]);
    ym2203_reset(&a->ym[1]);

    a->sound_latch = 0xFFu;
    a->reset_asserted = 0u;
    a->next_irq_z80_cyc = GNG_SND_IRQ_PERIOD;
    a->last_main_cycles = 0u;
    a->last_ym_z80_cyc = 0u;
    a->sample_accum = 0.0;
    a->hp_prev_x = 0.0f;
    a->hp_prev_y = 0.0f;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    a->snd_irqs = 0u;
    a->snd_missing = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;
    gng_audio_clear_buffers_ctx(a);
}

void gng_audio_catchup_ctx(GngAudio *a, uint64_t main_cycles) {
    if (!a || !a->enabled) {
        return;
    }
    if (main_cycles <= a->last_main_cycles) {
        return;
    }
    a->last_main_cycles = main_cycles;
    uint64_t target_z80 = main_cycles * 2u;

    while (a->snd_cpu.cycles < target_z80) {
        if (a->reset_asserted) {
            a->snd_cpu.cycles = target_z80;
            a->next_irq_z80_cyc = target_z80 + GNG_SND_IRQ_PERIOD;
            break;
        }
        uint64_t slice = (a->next_irq_z80_cyc < target_z80) ? a->next_irq_z80_cyc : target_z80;
        if (!a->snd_cpu.missing_hit) {
            gng_sound_z80_run(&a->snd_cpu, slice);
            if (a->snd_cpu.missing_hit) {
                a->snd_missing++;
                fprintf(stderr, "[WARN] GnG sound Z80 missing PC=0x%04X from 0x%04X\n",
                        a->snd_cpu.missing_pc, a->snd_cpu.missing_from);
            }
        } else {
            a->snd_cpu.cycles = slice;
        }
        if (a->snd_cpu.cycles < slice) {
            a->snd_cpu.cycles = slice;
        }
        if (a->snd_cpu.cycles >= a->next_irq_z80_cyc) {
            a->snd_cpu.irq_pending = 1u;
            a->snd_irqs++;
            a->next_irq_z80_cyc += GNG_SND_IRQ_PERIOD;
        }
    }

    catchup_ym(a, target_z80);
}

void gng_audio_latch_w(GngAudio *a, uint64_t main_cycles, uint8_t val) {
    if (!a) return;
    gng_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
}

void gng_audio_reset_line(GngAudio *a, uint64_t main_cycles, int asserted) {
    if (!a) return;
    gng_audio_catchup_ctx(a, main_cycles);
    uint8_t new_rst = asserted ? 1u : 0u;
    if (new_rst && !a->reset_asserted) {
        uint64_t cur_cyc = a->snd_cpu.cycles;
        z80_reset(&a->snd_cpu);
        a->snd_cpu.cycles = cur_cyc;
        a->snd_cpu.im = 1u;
        a->snd_cpu.missing_hit = 0u;
        a->snd_cpu.stop = 0u;
        ym2203_reset(&a->ym[0]);
        ym2203_reset(&a->ym[1]);
        a->next_irq_z80_cyc = cur_cyc + GNG_SND_IRQ_PERIOD;
    }
    a->reset_asserted = new_rst;
}

void gng_audio_save(const GngAudio *a, GngAudioSave *out) {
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
    out->reset_asserted = a->reset_asserted;
    out->next_irq_z80_cyc = a->next_irq_z80_cyc;
    out->last_main_cycles = a->last_main_cycles;
    out->last_ym_z80_cyc = a->last_ym_z80_cyc;
    out->sample_accum = a->sample_accum;
    out->hp_prev_x = a->hp_prev_x;
    out->hp_prev_y = a->hp_prev_y;
}

void gng_audio_restore(GngAudio *a, const GngAudioSave *in) {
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
    a->snd_cpu.cycles = in->snd_cycles;
    snd_attach(a);

    a->ym[0] = in->ym[0];
    a->ym[1] = in->ym[1];
    a->sound_latch = in->sound_latch;
    a->reset_asserted = in->reset_asserted;
    a->next_irq_z80_cyc = in->next_irq_z80_cyc;
    a->last_main_cycles = in->last_main_cycles;
    a->last_ym_z80_cyc = in->last_ym_z80_cyc;
    a->sample_accum = in->sample_accum;
    a->hp_prev_x = in->hp_prev_x;
    a->hp_prev_y = in->hp_prev_y;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    gng_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int gng_audio_open_waveout(GngAudio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = GNG_AUDIO_RATE;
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
    for (int i = 0; i < GNG_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(GNG_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void gng_audio_close_waveout(GngAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < GNG_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void gng_audio_clear_buffers_ctx(GngAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < GNG_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void gng_audio_submit_ctx(GngAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < GNG_WAVEOUT_BUFS; i++) {
        if ((a->whdr[i].dwFlags & WHDR_DONE) == 0) {
            queued++;
        }
    }
    if (queued == 0) {
        /* Pre-queue 2 silent cushion buffers (~33.5 ms) before playback starts / after underrun */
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
            a->wpos = (a->wpos + 1) % GNG_WAVEOUT_BUFS;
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
        int chunk = (remain > GNG_WAVEOUT_SAMPLES) ? GNG_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % GNG_WAVEOUT_BUFS;
        offset += chunk;
        remain -= chunk;
        queued++;
    }
    /* Gentle Dynamic Rate Control targeting 3 queued buffers (~50 ms) */
    int err = queued - 3;
    if (err < -3) err = -3;
    if (err > 3) err = 3;
    a->drc_ratio = 1.0 + 0.002 * (double)err;
    a->pcm_count = 0;
}
#else
int  gng_audio_open_waveout(GngAudio *a) { (void)a; return 0; }
void gng_audio_close_waveout(GngAudio *a) { (void)a; }
void gng_audio_clear_buffers_ctx(GngAudio *a) { a->pcm_count = 0; }
void gng_audio_submit_ctx(GngAudio *a) { a->pcm_count = 0; }
#endif

/* Driver-level global wrappers */
int  gng_audio_open(void)               { return g_audio_ctx ? gng_audio_open_waveout(g_audio_ctx) : 0; }
void gng_audio_close(void)              { if (g_audio_ctx) gng_audio_close_waveout(g_audio_ctx); }
void gng_audio_set_muted(int muted)     { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  gng_audio_is_muted(void)           { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void gng_audio_clear_buffers(void)      { if (g_audio_ctx) gng_audio_clear_buffers_ctx(g_audio_ctx); }
void gng_audio_catchup(uint64_t cyc)    { if (g_audio_ctx) gng_audio_catchup_ctx(g_audio_ctx, cyc); }
void gng_audio_submit(void)             { if (g_audio_ctx) gng_audio_submit_ctx(g_audio_ctx); }
void gng_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

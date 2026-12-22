#include "audio.h"
#include "z80_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Double Dragon II audio clocks from MAME ddragon.cpp:1076-1103:
 *   Main HD6309E E-clock = 3.0 MHz
 *   Sound Z80 clock      = 3.579545 MHz (NMI = soundlatch, IRQ = YM2151)
 *   YM2151 (OPM)         = 3.579545 MHz
 *   OKI MSM6295          = 1.056 MHz, PIN7_HIGH (/132 => 8000 Hz)
 */
#define DDRAGON2_MAIN_CLOCK_HZ       3000000.0
#define DDRAGON2_SND_CLOCK_HZ        3579545.0
#define DDRAGON2_YM_CLOCK_HZ         3579545.0
#define DDRAGON2_OKI_CLOCK_HZ        1056000.0
#define DDRAGON2_MAIN_CYC_PER_SAMPLE (DDRAGON2_MAIN_CLOCK_HZ / (double)DDRAGON2_AUDIO_RATE)
#define DDRAGON2_SND_PER_MAIN        (DDRAGON2_SND_CLOCK_HZ / DDRAGON2_MAIN_CLOCK_HZ)

static Ddragon2Audio *g_audio_ctx = NULL;

void ddragon2_audio_bind(Ddragon2Audio *a) {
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

static void emit_sample(Ddragon2Audio *a, float raw) {
    /* 1st-order DC-blocking high-pass filter (~20 Hz at 44.1 kHz) */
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

    if (!a->muted && a->pcm_count < DDRAGON2_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

static void update_ym_irq(Ddragon2Audio *a) {
    uint8_t active = ym2151_irq_active(&a->ym) ? 1u : 0u;
    if (active && !a->prev_irq) {
        a->snd_irqs++;
    }
    a->prev_irq = active;
    a->snd_cpu.irq_pending = active;
    a->snd_cpu.irq_vec = 0x0038u;
}

static uint8_t snd_hw_read(Z80CPU *c, uint16_t addr) {
    Ddragon2Audio *a = (Ddragon2Audio *)c->user;
    if (addr == 0x8800u || addr == 0x8801u) {
        return ym2151_read(&a->ym, (uint8_t)(addr & 1u));
    }
    if (addr == 0x9800u) {
        return okim6295_read(&a->oki);
    }
    if (addr == 0xA000u) {
        return a->sound_latch;
    }
    return 0xFFu;
}

static void snd_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    Ddragon2Audio *a = (Ddragon2Audio *)c->user;
    if (addr == 0x8800u || addr == 0x8801u) {
        ym2151_write(&a->ym, (uint8_t)(addr & 1u), val);
        update_ym_irq(a);
        return;
    }
    if (addr == 0x9800u) {
        okim6295_write(&a->oki, val, a->oki_rom, OKIM6295_ROM_SIZE);
        return;
    }
}

static void snd_attach(Ddragon2Audio *a) {
    a->snd_cpu.bank_start   = 0u;
    a->snd_cpu.bank_end     = 0u;
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.port_read    = NULL;
    a->snd_cpu.port_write   = NULL;
    a->snd_cpu.ram_exec     = NULL;
    a->snd_cpu.user         = a;
    a->snd_cpu.missing_path = NULL;

    /* MAME ddragon.cpp:587-594 ddragon2_sound_map */
    z80_set_pages(&a->snd_cpu, 0x0000u, 0x7FFFu, Z80_PAGE_ROM);
    z80_set_pages(&a->snd_cpu, 0x8000u, 0x87FFu, Z80_PAGE_RAM);
    z80_set_pages(&a->snd_cpu, 0x8800u, 0xFFFFu, Z80_PAGE_HW);
}

static void clear_buffers_ctx(Ddragon2Audio *a);

int ddragon2_audio_load_roms(Ddragon2Audio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "26ad-0.bin", a->rom, sizeof(a->rom))) {
        return 0;
    }
    if (!load_exact(rom_dir, "26j6-0.bin", a->oki_rom + 0x00000u, 0x20000u)) {
        return 0;
    }
    if (!load_exact(rom_dir, "26j7-0.bin", a->oki_rom + 0x20000u, 0x20000u)) {
        return 0;
    }
    ym2151_init_tables();
    okim6295_init_tables();
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    ddragon2_audio_reset(a);
    return 1;
}

void ddragon2_audio_reset(Ddragon2Audio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(&a->snd_cpu.mem[0x0000], a->rom, sizeof(a->rom));
    snd_attach(a);
    z80_reset(&a->snd_cpu);
    a->snd_cpu.im = 1u;

    ym2151_reset(&a->ym);
    okim6295_reset(&a->oki, 1u); /* PIN7_HIGH: /132 => 8 kHz @ 1.056 MHz */

    a->sound_latch       = 0x00u;
    a->prev_irq          = 0u;
    a->last_main_cycles  = 0u;
    a->next_sample_cyc   = DDRAGON2_MAIN_CYC_PER_SAMPLE;
    a->hp_prev_x         = 0.0f;
    a->hp_prev_y         = 0.0f;
    a->pcm_count         = 0;
    a->drc_ratio         = 1.0;
    a->snd_nmis          = 0u;
    a->snd_irqs          = 0u;
    a->snd_missing       = 0u;
    a->samples_generated = 0u;
    a->peak_sample       = 0;
    clear_buffers_ctx(a);
}

static void step_snd_cpu(Ddragon2Audio *a, uint64_t snd_target) {
    if (!a->snd_cpu.missing_hit && a->snd_cpu.cycles < snd_target) {
        ddragon2_sound_z80_run(&a->snd_cpu, snd_target);
        if (a->snd_cpu.missing_hit) {
            a->snd_missing++;
            fprintf(stderr, "[WARN] Double Dragon II sound Z80 missing PC=0x%04X from 0x%04X\n",
                    (unsigned)a->snd_cpu.missing_pc, (unsigned)a->snd_cpu.missing_from);
        }
    }
    if (a->snd_cpu.cycles < snd_target) {
        a->snd_cpu.cycles = snd_target;
    }
}

void ddragon2_audio_catchup_ctx(Ddragon2Audio *a, uint64_t main_cycles) {
    if (!a || !a->enabled) {
        return;
    }
    if (main_cycles <= a->last_main_cycles) {
        return;
    }
    a->last_main_cycles = main_cycles;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = DDRAGON2_MAIN_CYC_PER_SAMPLE * spd * ratio;
    double eff_out_rate = (double)DDRAGON2_AUDIO_RATE / ratio;

    while (a->next_sample_cyc <= (double)main_cycles) {
        uint64_t snd_cyc = (uint64_t)(a->next_sample_cyc * DDRAGON2_SND_PER_MAIN);
        step_snd_cpu(a, snd_cyc);

        float fm = ym2151_render_sample(&a->ym, DDRAGON2_YM_CLOCK_HZ, eff_out_rate);
        update_ym_irq(a);
        float oki = okim6295_render_sample(&a->oki, a->oki_rom, OKIM6295_ROM_SIZE,
                                           DDRAGON2_OKI_CLOCK_HZ, eff_out_rate);
        float raw = fm * 0.75f + oki * 0.25f;
        emit_sample(a, raw);

        a->next_sample_cyc += cyc_per_samp;
    }

    uint64_t snd_end = (uint64_t)((double)main_cycles * DDRAGON2_SND_PER_MAIN);
    step_snd_cpu(a, snd_end);
}

void ddragon2_audio_write_latch(Ddragon2Audio *a, uint8_t val, uint64_t main_cycles) {
    if (!a) return;
    ddragon2_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
    a->snd_nmis++;
    a->snd_cpu.nmi_pending = 1u;
}

void ddragon2_audio_save(const Ddragon2Audio *a, Ddragon2AudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->af          = a->snd_cpu.af;
    out->bc          = a->snd_cpu.bc;
    out->de          = a->snd_cpu.de;
    out->hl          = a->snd_cpu.hl;
    out->af2         = a->snd_cpu.af2;
    out->bc2         = a->snd_cpu.bc2;
    out->de2         = a->snd_cpu.de2;
    out->hl2         = a->snd_cpu.hl2;
    out->ix          = a->snd_cpu.ix;
    out->iy          = a->snd_cpu.iy;
    out->sp          = a->snd_cpu.sp;
    out->pc          = a->snd_cpu.pc;
    out->i           = a->snd_cpu.i;
    out->r           = a->snd_cpu.r;
    out->iff1        = a->snd_cpu.iff1;
    out->iff2        = a->snd_cpu.iff2;
    out->im          = a->snd_cpu.im;
    out->halted      = a->snd_cpu.halted;
    out->nmi_pending = a->snd_cpu.nmi_pending;
    out->irq_pending = a->snd_cpu.irq_pending;
    out->irq_vec     = a->snd_cpu.irq_vec;
    out->ei_delay    = a->snd_cpu.ei_delay;
    out->snd_cycles  = a->snd_cpu.cycles;

    memcpy(out->ram, &a->snd_cpu.mem[0x8000], sizeof(out->ram));
    out->ym               = a->ym;
    out->oki              = a->oki;
    out->sound_latch      = a->sound_latch;
    out->prev_irq         = a->prev_irq;
    out->last_main_cycles = a->last_main_cycles;
    out->next_sample_cyc  = a->next_sample_cyc;
    out->hp_prev_x        = a->hp_prev_x;
    out->hp_prev_y        = a->hp_prev_y;
}

void ddragon2_audio_load(Ddragon2Audio *a, const Ddragon2AudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(&a->snd_cpu.mem[0x0000], a->rom, sizeof(a->rom));
    memcpy(&a->snd_cpu.mem[0x8000], in->ram, sizeof(in->ram));
    a->snd_cpu.af          = in->af;
    a->snd_cpu.bc          = in->bc;
    a->snd_cpu.de          = in->de;
    a->snd_cpu.hl          = in->hl;
    a->snd_cpu.af2         = in->af2;
    a->snd_cpu.bc2         = in->bc2;
    a->snd_cpu.de2         = in->de2;
    a->snd_cpu.hl2         = in->hl2;
    a->snd_cpu.ix          = in->ix;
    a->snd_cpu.iy          = in->iy;
    a->snd_cpu.sp          = in->sp;
    a->snd_cpu.pc          = in->pc;
    a->snd_cpu.i           = in->i;
    a->snd_cpu.r           = in->r;
    a->snd_cpu.iff1        = in->iff1;
    a->snd_cpu.iff2        = in->iff2;
    a->snd_cpu.im          = in->im;
    a->snd_cpu.halted      = in->halted;
    a->snd_cpu.nmi_pending = in->nmi_pending;
    a->snd_cpu.irq_pending = in->irq_pending;
    a->snd_cpu.irq_vec     = in->irq_vec;
    a->snd_cpu.ei_delay    = in->ei_delay;
    a->snd_cpu.cycles      = in->snd_cycles;
    snd_attach(a);

    a->ym               = in->ym;
    a->oki              = in->oki;
    a->sound_latch      = in->sound_latch;
    a->prev_irq         = in->prev_irq;
    a->last_main_cycles = in->last_main_cycles;
    a->next_sample_cyc  = in->next_sample_cyc;
    a->hp_prev_x        = in->hp_prev_x;
    a->hp_prev_y        = in->hp_prev_y;
    a->pcm_count        = 0;
    a->drc_ratio        = 1.0;
    clear_buffers_ctx(a);
}

#ifdef _WIN32
static int open_waveout_ctx(Ddragon2Audio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = DDRAGON2_AUDIO_RATE;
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
    for (int i = 0; i < DDRAGON2_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(DDRAGON2_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

static void close_waveout_ctx(Ddragon2Audio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < DDRAGON2_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

static void clear_buffers_ctx(Ddragon2Audio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < DDRAGON2_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

static void submit_ctx(Ddragon2Audio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < DDRAGON2_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % DDRAGON2_WAVEOUT_BUFS;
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
        int chunk = (remain > DDRAGON2_WAVEOUT_SAMPLES) ? DDRAGON2_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % DDRAGON2_WAVEOUT_BUFS;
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
static int  open_waveout_ctx(Ddragon2Audio *a) { (void)a; return 0; }
static void close_waveout_ctx(Ddragon2Audio *a) { (void)a; }
static void clear_buffers_ctx(Ddragon2Audio *a) { a->pcm_count = 0; }
static void submit_ctx(Ddragon2Audio *a) { a->pcm_count = 0; }
#endif

int  ddragon2_audio_open(void)            { return g_audio_ctx ? open_waveout_ctx(g_audio_ctx) : 0; }
void ddragon2_audio_close(void)           { if (g_audio_ctx) close_waveout_ctx(g_audio_ctx); }
void ddragon2_audio_set_muted(int muted)  { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  ddragon2_audio_is_muted(void)        { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void ddragon2_audio_clear_buffers(void)   { if (g_audio_ctx) clear_buffers_ctx(g_audio_ctx); }
void ddragon2_audio_catchup(uint64_t cyc) { if (g_audio_ctx) ddragon2_audio_catchup_ctx(g_audio_ctx, cyc); }
void ddragon2_audio_submit(void)          { if (g_audio_ctx) submit_ctx(g_audio_ctx); }
void ddragon2_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

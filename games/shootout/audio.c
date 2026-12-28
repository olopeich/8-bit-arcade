#include "audio.h"
#include "m6502_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Shoot Out (DE-0219) clocks from MAME shootout.cpp:537-561:
 *   XTAL       = 12.000 MHz
 *   Main 6502  = XTAL / 6 = 2,000,000 Hz
 *   Sound 6502 = XTAL / 8 = 1,500,000 Hz (0.75x main)
 *   YM2203 OPN = XTAL / 8 = 1,500,000 Hz (MMIO 0x4000..0x4001)
 */
#define SHOOTOUT_MAIN_CLOCK_HZ   2000000.0
#define SHOOTOUT_SND_CLOCK_HZ    1500000.0
#define SHOOTOUT_YM_CLOCK_HZ     1500000.0
#define SHOOTOUT_MAIN_PER_SAMPLE (SHOOTOUT_MAIN_CLOCK_HZ / (double)SHOOTOUT_AUDIO_RATE)
#define SHOOTOUT_SND_RATIO       (SHOOTOUT_SND_CLOCK_HZ / SHOOTOUT_MAIN_CLOCK_HZ)

static ShootoutAudio *g_audio_ctx = NULL;

void shootout_audio_bind(ShootoutAudio *a) {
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

static void emit_sample(ShootoutAudio *a, float raw) {
    /* 1st-order DC-blocking HPF (~20 Hz at 44.1 kHz) removes SSG unipolar DC */
    float y = raw - a->hp_prev_x + 0.997f * a->hp_prev_y;
    a->hp_prev_x = raw;
    a->hp_prev_y = y;

    /* Single YM2203 (ym2203.c scales to 0.30f for dual-chip headroom) -> 2.0f for 1x chip */
    float scaled = y * (32768.0f * 2.0f);
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < SHOOTOUT_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

static void update_ym_irq(ShootoutAudio *a) {
    uint8_t active = ym2203_irq_active(&a->ym) ? 1u : 0u;
    if (active && !a->prev_irq) {
        a->snd_irqs++;
    }
    a->prev_irq = active;
    m6502_set_irq(&a->snd_cpu, active);
}

static uint8_t snd_hw_read(M6502CPU *c, uint16_t addr) {
    ShootoutAudio *a = (ShootoutAudio *)c->hw_ctx;
    if (addr == 0x4000u || addr == 0x4001u) {
        return ym2203_read(&a->ym, (uint8_t)(addr & 1u));
    }
    if (addr == 0xA000u) {
        a->latch_reads++;
        m6502_set_nmi(c, 0);
        return a->sound_latch;
    }
    return 0xFFu;
}

static void snd_hw_write(M6502CPU *c, uint16_t addr, uint8_t val) {
    ShootoutAudio *a = (ShootoutAudio *)c->hw_ctx;
    if (addr == 0x4000u || addr == 0x4001u) {
        ym2203_write(&a->ym, (uint8_t)(addr & 1u), val);
        update_ym_irq(a);
    }
    /* 0xD000 is nopw() in MAME shootout.cpp:362 */
}

static void snd_attach(ShootoutAudio *a) {
    a->snd_cpu.hw_ctx       = a;
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.missing_path = NULL;
    a->snd_cpu.decimal_disabled = 0u; /* Real MOS 6502: BCD active */

    /* MAME shootout.cpp:355-363 audio_map */
    m6502_map_pages(&a->snd_cpu, 0x00u, 0x07u, M6502_PAGE_RAM, M6502_PAGE_RAM);
    m6502_map_pages(&a->snd_cpu, 0x08u, 0xBFu, M6502_PAGE_HW,  M6502_PAGE_HW);
    m6502_map_pages(&a->snd_cpu, 0xC0u, 0xFFu, M6502_PAGE_ROM, M6502_PAGE_HW);
}

int shootout_audio_load_roms(ShootoutAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "cu09.j1", a->rom, sizeof(a->rom))) {
        return 0;
    }
    ym2203_init_tables();
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    a->drc_ratio = 1.0;
    shootout_audio_reset(a);
    return 1;
}

void shootout_audio_reset(ShootoutAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(&a->snd_cpu.mem[0xC000u], a->rom, sizeof(a->rom));
    snd_attach(a);
    m6502_reset(&a->snd_cpu);

    ym2203_reset(&a->ym);

    a->sound_latch = 0x00u;
    a->prev_irq = 0u;
    a->last_main_cycles = 0u;
    a->next_sample_cyc = SHOOTOUT_MAIN_PER_SAMPLE;
    a->hp_prev_x = 0.0f;
    a->hp_prev_y = 0.0f;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    a->snd_irqs = 0u;
    a->snd_nmis = 0u;
    a->latch_reads = 0u;
    a->snd_missing = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;
    shootout_audio_clear_buffers_ctx(a);
}

static void run_snd_to(ShootoutAudio *a, uint64_t target_snd) {
    if (a->snd_cpu.cycles >= target_snd) {
        return;
    }
    if (!a->snd_cpu.missing_hit) {
        shootout_sound_m6502_run(&a->snd_cpu, target_snd);
        if (a->snd_cpu.missing_hit) {
            a->snd_missing++;
            fprintf(stderr, "[WARN] Shoot Out sound M6502 missing PC=0x%04X from 0x%04X\n",
                    (unsigned)a->snd_cpu.missing_pc, (unsigned)a->snd_cpu.missing_from);
        }
    }
    if (a->snd_cpu.cycles < target_snd) {
        a->snd_cpu.cycles = target_snd;
    }
}

void shootout_audio_catchup_ctx(ShootoutAudio *a, uint64_t main_cycles) {
    if (!a || !a->enabled) {
        return;
    }
    if (main_cycles <= a->last_main_cycles) {
        return;
    }
    a->last_main_cycles = main_cycles;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double main_per_samp = SHOOTOUT_MAIN_PER_SAMPLE * spd * ratio;
    double eff_out_rate = (double)SHOOTOUT_AUDIO_RATE / ratio;

    while (a->next_sample_cyc <= (double)main_cycles) {
        uint64_t target_snd = (uint64_t)(a->next_sample_cyc * SHOOTOUT_SND_RATIO);
        run_snd_to(a, target_snd);

        float s = ym2203_render_sample(&a->ym, SHOOTOUT_YM_CLOCK_HZ, eff_out_rate);
        update_ym_irq(a);
        emit_sample(a, s);

        a->next_sample_cyc += main_per_samp;
    }

    run_snd_to(a, (uint64_t)((double)main_cycles * SHOOTOUT_SND_RATIO));
}

void shootout_audio_command_w(ShootoutAudio *a, uint64_t main_cycles, uint8_t val) {
    if (!a) return;
    shootout_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
    m6502_set_nmi(&a->snd_cpu, 1);
    a->snd_nmis++;
    /* Match MAME shootout.cpp:300 (~200 us reply window fixes missing title music) */
    run_snd_to(a, a->snd_cpu.cycles + 300u);
}

void shootout_audio_save(const ShootoutAudio *a, ShootoutAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->a = a->snd_cpu.a;
    out->x = a->snd_cpu.x;
    out->y = a->snd_cpu.y;
    out->sp = a->snd_cpu.sp;
    out->p = a->snd_cpu.p;
    out->pc = a->snd_cpu.pc;
    out->nmi_line = a->snd_cpu.nmi_line;
    out->nmi_pending = a->snd_cpu.nmi_pending;
    out->irq_line = a->snd_cpu.irq_line;
    out->snd_cycles = a->snd_cpu.cycles;
    memcpy(out->ram, &a->snd_cpu.mem[0x0000], sizeof(out->ram));
    out->ym = a->ym;
    out->sound_latch = a->sound_latch;
    out->prev_irq = a->prev_irq;
    out->last_main_cycles = a->last_main_cycles;
    out->next_sample_cyc = a->next_sample_cyc;
    out->hp_prev_x = a->hp_prev_x;
    out->hp_prev_y = a->hp_prev_y;
}

void shootout_audio_restore(ShootoutAudio *a, const ShootoutAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(&a->snd_cpu.mem[0x0000], in->ram, sizeof(in->ram));
    memcpy(&a->snd_cpu.mem[0xC000], a->rom, sizeof(a->rom));
    a->snd_cpu.a = in->a;
    a->snd_cpu.x = in->x;
    a->snd_cpu.y = in->y;
    a->snd_cpu.sp = in->sp;
    a->snd_cpu.p = in->p;
    a->snd_cpu.pc = in->pc;
    a->snd_cpu.nmi_line = in->nmi_line;
    a->snd_cpu.nmi_pending = in->nmi_pending;
    a->snd_cpu.irq_line = in->irq_line;
    a->snd_cpu.cycles = in->snd_cycles;
    snd_attach(a);

    a->ym = in->ym;
    a->sound_latch = in->sound_latch;
    a->prev_irq = in->prev_irq;
    a->last_main_cycles = in->last_main_cycles;
    a->next_sample_cyc = in->next_sample_cyc;
    a->hp_prev_x = in->hp_prev_x;
    a->hp_prev_y = in->hp_prev_y;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    shootout_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int shootout_audio_open_waveout(ShootoutAudio *a) {
    if (a->waveout_open) return 1;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = SHOOTOUT_AUDIO_RATE;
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
    for (int i = 0; i < SHOOTOUT_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(SHOOTOUT_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void shootout_audio_close_waveout(ShootoutAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < SHOOTOUT_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void shootout_audio_clear_buffers_ctx(ShootoutAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < SHOOTOUT_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void shootout_audio_submit_ctx(ShootoutAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < SHOOTOUT_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % SHOOTOUT_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > SHOOTOUT_WAVEOUT_SAMPLES) ? SHOOTOUT_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % SHOOTOUT_WAVEOUT_BUFS;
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
int  shootout_audio_open_waveout(ShootoutAudio *a) { (void)a; return 0; }
void shootout_audio_close_waveout(ShootoutAudio *a) { (void)a; }
void shootout_audio_clear_buffers_ctx(ShootoutAudio *a) { a->pcm_count = 0; }
void shootout_audio_submit_ctx(ShootoutAudio *a) { a->pcm_count = 0; }
#endif

int  shootout_audio_open(void)            { return g_audio_ctx ? shootout_audio_open_waveout(g_audio_ctx) : 0; }
void shootout_audio_close(void)           { if (g_audio_ctx) shootout_audio_close_waveout(g_audio_ctx); }
void shootout_audio_set_muted(int muted)  { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  shootout_audio_is_muted(void)        { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void shootout_audio_clear_buffers(void)   { if (g_audio_ctx) shootout_audio_clear_buffers_ctx(g_audio_ctx); }
void shootout_audio_catchup(uint64_t cyc) { if (g_audio_ctx) shootout_audio_catchup_ctx(g_audio_ctx, cyc); }
void shootout_audio_submit(void)          { if (g_audio_ctx) shootout_audio_submit_ctx(g_audio_ctx); }
void shootout_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

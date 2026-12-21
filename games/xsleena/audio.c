#include "audio.h"
#include "m6809_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Xain'd Sleena audio clocks from MAME xain.cpp:168-171, 503-535:
 *   Sound MC6809 E-clock = 1.5 MHz (exact 1:1 with maincpu E-clock)
 *   YM2203 x 2           = 3.0 MHz each (MCU_CLOCK = 12 MHz / 4)
 */
#define XSLEENA_SND_CLOCK_HZ   1500000.0
#define XSLEENA_YM_CLOCK_HZ    3000000.0
#define XSLEENA_CYC_PER_SAMPLE (XSLEENA_SND_CLOCK_HZ / (double)XSLEENA_AUDIO_RATE)

static XsleenaAudio *g_audio_ctx = NULL;

void xsleena_audio_bind(XsleenaAudio *a) {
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

static void emit_sample(XsleenaAudio *a, float raw) {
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

    if (!a->muted && a->pcm_count < XSLEENA_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

static void update_ym1_firq(XsleenaAudio *a) {
    uint8_t active = ym2203_irq_active(&a->ym[0]) ? 1u : 0u;
    if (active && !a->prev_firq) {
        a->snd_firqs++;
    }
    a->prev_firq = active;
    m6809_set_firq(&a->snd_cpu, active);
}

static uint8_t snd_hw_read(M6809CPU *c, uint16_t addr) {
    XsleenaAudio *a = (XsleenaAudio *)c->hw_ctx;
    if (addr == 0x1000u) {
        m6809_set_irq(&a->snd_cpu, 0);
        return a->sound_latch;
    }
    if (addr == 0x2800u || addr == 0x2801u) {
        return ym2203_read(&a->ym[0], (uint8_t)(addr & 1u));
    }
    if (addr == 0x3000u || addr == 0x3001u) {
        return ym2203_read(&a->ym[1], (uint8_t)(addr & 1u));
    }
    return 0xFFu;
}

static void snd_hw_write(M6809CPU *c, uint16_t addr, uint8_t val) {
    XsleenaAudio *a = (XsleenaAudio *)c->hw_ctx;
    if (addr == 0x2800u || addr == 0x2801u) {
        ym2203_write(&a->ym[0], (uint8_t)(addr & 1u), val);
        update_ym1_firq(a);
        return;
    }
    if (addr == 0x3000u || addr == 0x3001u) {
        ym2203_write(&a->ym[1], (uint8_t)(addr & 1u), val);
    }
}

static void snd_attach(XsleenaAudio *a) {
    a->snd_cpu.bank_start   = 0u;
    a->snd_cpu.bank_end     = 0u;
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.ram_exec     = NULL;
    a->snd_cpu.hw_ctx       = a;
    a->snd_cpu.missing_path = NULL;

    /* MAME xain.cpp:366-373 sound_map */
    m6809_map_pages(&a->snd_cpu, 0x00u, 0x07u, M6809_PAGE_RAM, M6809_PAGE_RAM);
    m6809_map_pages(&a->snd_cpu, 0x08u, 0x7Fu, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(&a->snd_cpu, 0x80u, 0xFFu, M6809_PAGE_ROM, M6809_PAGE_ROM);
}

static void clear_buffers_ctx(XsleenaAudio *a);

int xsleena_audio_load_roms(XsleenaAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "p2-0.ic49", a->rom, sizeof(a->rom))) {
        return 0;
    }
    ym2203_init_tables();
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    xsleena_audio_reset(a);
    return 1;
}

void xsleena_audio_reset(XsleenaAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(&a->snd_cpu.mem[0x8000], a->rom, sizeof(a->rom));
    snd_attach(a);
    m6809_reset(&a->snd_cpu);

    ym2203_reset(&a->ym[0]);
    ym2203_reset(&a->ym[1]);

    a->sound_latch       = 0x00u;
    a->prev_firq         = 0u;
    a->last_main_cycles  = 0u;
    a->next_sample_cyc   = XSLEENA_CYC_PER_SAMPLE;
    a->hp_prev_x         = 0.0f;
    a->hp_prev_y         = 0.0f;
    a->pcm_count         = 0;
    a->drc_ratio         = 1.0;
    a->snd_irqs          = 0u;
    a->snd_firqs         = 0u;
    a->snd_missing       = 0u;
    a->samples_generated = 0u;
    a->peak_sample       = 0;
    clear_buffers_ctx(a);
}

void xsleena_audio_catchup_ctx(XsleenaAudio *a, uint64_t main_cycles) {
    if (!a || !a->enabled) {
        return;
    }
    if (main_cycles <= a->last_main_cycles) {
        return;
    }
    a->last_main_cycles = main_cycles;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = XSLEENA_CYC_PER_SAMPLE * spd * ratio;
    double eff_out_rate = (double)XSLEENA_AUDIO_RATE / ratio;

    while (a->next_sample_cyc <= (double)main_cycles) {
        uint64_t target = (uint64_t)a->next_sample_cyc;
        if (!a->snd_cpu.missing_hit && a->snd_cpu.cycles < target) {
            xsleena_sound_m6809_run(&a->snd_cpu, target);
            if (a->snd_cpu.missing_hit) {
                a->snd_missing++;
                fprintf(stderr, "[WARN] Xain'd Sleena sound MC6809 missing PC=0x%04X from 0x%04X\n",
                        (unsigned)a->snd_cpu.missing_key, (unsigned)a->snd_cpu.missing_from);
            }
        }
        if (a->snd_cpu.cycles < target) {
            a->snd_cpu.cycles = target;
        }

        float s0 = ym2203_render_sample(&a->ym[0], XSLEENA_YM_CLOCK_HZ, eff_out_rate);
        float s1 = ym2203_render_sample(&a->ym[1], XSLEENA_YM_CLOCK_HZ, eff_out_rate);
        update_ym1_firq(a);
        emit_sample(a, s0 + s1);

        a->next_sample_cyc += cyc_per_samp;
    }

    if (!a->snd_cpu.missing_hit && a->snd_cpu.cycles < main_cycles) {
        xsleena_sound_m6809_run(&a->snd_cpu, main_cycles);
        if (a->snd_cpu.missing_hit) {
            a->snd_missing++;
            fprintf(stderr, "[WARN] Xain'd Sleena sound MC6809 missing PC=0x%04X from 0x%04X\n",
                    (unsigned)a->snd_cpu.missing_key, (unsigned)a->snd_cpu.missing_from);
        }
    }
    if (a->snd_cpu.cycles < main_cycles) {
        a->snd_cpu.cycles = main_cycles;
    }
}

void xsleena_audio_write_latch(XsleenaAudio *a, uint8_t val, uint64_t main_cycles) {
    if (!a) return;
    xsleena_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
    a->snd_irqs++;
    m6809_set_irq(&a->snd_cpu, 1);
}

void xsleena_audio_save(const XsleenaAudio *a, XsleenaAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->d               = a->snd_cpu.d;
    out->x               = a->snd_cpu.x;
    out->y               = a->snd_cpu.y;
    out->u               = a->snd_cpu.u;
    out->s               = a->snd_cpu.s;
    out->pc              = a->snd_cpu.pc;
    out->dp              = a->snd_cpu.dp;
    out->cc              = a->snd_cpu.cc;
    out->irq_line        = a->snd_cpu.irq_line;
    out->irq_hold        = a->snd_cpu.irq_hold;
    out->firq_line       = a->snd_cpu.firq_line;
    out->nmi_line        = a->snd_cpu.nmi_line;
    out->nmi_asserted    = a->snd_cpu.nmi_asserted;
    out->lds_encountered = a->snd_cpu.lds_encountered;
    out->sync_wait       = a->snd_cpu.sync_wait;
    out->cwai_wait       = a->snd_cpu.cwai_wait;
    out->snd_cycles      = a->snd_cpu.cycles;

    memcpy(out->ram, a->snd_cpu.mem, sizeof(out->ram));
    out->ym[0] = a->ym[0];
    out->ym[1] = a->ym[1];
    out->sound_latch      = a->sound_latch;
    out->last_main_cycles = a->last_main_cycles;
    out->next_sample_cyc  = a->next_sample_cyc;
    out->hp_prev_x        = a->hp_prev_x;
    out->hp_prev_y        = a->hp_prev_y;
}

void xsleena_audio_load(XsleenaAudio *a, const XsleenaAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, in->ram, sizeof(in->ram));
    memcpy(&a->snd_cpu.mem[0x8000], a->rom, sizeof(a->rom));
    a->snd_cpu.d               = in->d;
    a->snd_cpu.x               = in->x;
    a->snd_cpu.y               = in->y;
    a->snd_cpu.u               = in->u;
    a->snd_cpu.s               = in->s;
    a->snd_cpu.pc              = in->pc;
    a->snd_cpu.dp              = in->dp;
    a->snd_cpu.cc              = in->cc;
    a->snd_cpu.irq_line        = in->irq_line;
    a->snd_cpu.irq_hold        = in->irq_hold;
    a->snd_cpu.firq_line       = in->firq_line;
    a->snd_cpu.nmi_line        = in->nmi_line;
    a->snd_cpu.nmi_asserted    = in->nmi_asserted;
    a->snd_cpu.lds_encountered = in->lds_encountered;
    a->snd_cpu.sync_wait       = in->sync_wait;
    a->snd_cpu.cwai_wait       = in->cwai_wait;
    a->snd_cpu.cycles          = in->snd_cycles;
    snd_attach(a);

    a->ym[0] = in->ym[0];
    a->ym[1] = in->ym[1];
    a->sound_latch      = in->sound_latch;
    a->prev_firq        = ym2203_irq_active(&a->ym[0]) ? 1u : 0u;
    a->last_main_cycles = in->last_main_cycles;
    a->next_sample_cyc  = in->next_sample_cyc;
    a->hp_prev_x        = in->hp_prev_x;
    a->hp_prev_y        = in->hp_prev_y;
    a->pcm_count        = 0;
    a->drc_ratio        = 1.0;
    clear_buffers_ctx(a);
}

#ifdef _WIN32
static int open_waveout_ctx(XsleenaAudio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = XSLEENA_AUDIO_RATE;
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
    for (int i = 0; i < XSLEENA_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(XSLEENA_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

static void close_waveout_ctx(XsleenaAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < XSLEENA_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

static void clear_buffers_ctx(XsleenaAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < XSLEENA_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

static void submit_ctx(XsleenaAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < XSLEENA_WAVEOUT_BUFS; i++) {
        if ((a->whdr[i].dwFlags & WHDR_DONE) == 0) {
            queued++;
        }
    }
    if (queued == 0) {
        /* Pre-queue 2 silent cushion buffers (~33.5 ms) */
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
            a->wpos = (a->wpos + 1) % XSLEENA_WAVEOUT_BUFS;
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
        int chunk = (remain > XSLEENA_WAVEOUT_SAMPLES) ? XSLEENA_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % XSLEENA_WAVEOUT_BUFS;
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
static int  open_waveout_ctx(XsleenaAudio *a) { (void)a; return 0; }
static void close_waveout_ctx(XsleenaAudio *a) { (void)a; }
static void clear_buffers_ctx(XsleenaAudio *a) { a->pcm_count = 0; }
static void submit_ctx(XsleenaAudio *a) { a->pcm_count = 0; }
#endif

/* Driver-level global wrappers */
int  xsleena_audio_open(void)            { return g_audio_ctx ? open_waveout_ctx(g_audio_ctx) : 0; }
void xsleena_audio_close(void)           { if (g_audio_ctx) close_waveout_ctx(g_audio_ctx); }
void xsleena_audio_set_muted(int muted)  { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  xsleena_audio_is_muted(void)        { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void xsleena_audio_clear_buffers(void)   { if (g_audio_ctx) clear_buffers_ctx(g_audio_ctx); }
void xsleena_audio_catchup(uint64_t cyc) { if (g_audio_ctx) xsleena_audio_catchup_ctx(g_audio_ctx, cyc); }
void xsleena_audio_submit(void)          { if (g_audio_ctx) submit_ctx(g_audio_ctx); }
void xsleena_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

#include "audio.h"
#include "m6809_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Contra (GX633) audio clocks from MAME src/mame/konami/contra.cpp:
 *   Main HD6309E  = 24.000 MHz / 8    = 3.000000 MHz
 *   Sound MC6809E = 3.579545 MHz / 2  = 1.7897725 MHz
 *   YM2151 OPM    = 3.579545 MHz (stereo L/R, 0.60/0.60)
 */
#define CONTRA_MAIN_CLOCK_HZ   3000000.0
#define CONTRA_SND_CLOCK_HZ    1789772.5
#define CONTRA_YM_CLOCK_HZ     3579545.0
#define CONTRA_SND_PER_SAMPLE  (CONTRA_SND_CLOCK_HZ / (double)CONTRA_AUDIO_RATE)

static ContraAudio *g_audio_ctx = NULL;

void contra_audio_bind(ContraAudio *a) {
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

static int16_t clamp_pcm(float x) {
    float scaled = x * 32768.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    return (int16_t)scaled;
}

static void emit_sample(ContraAudio *a, float in_l, float in_r) {
    /* Independent 1st-order DC-blocking HPF (~20 Hz at 44.1 kHz) per channel */
    float yl = in_l - a->hp_prev_x_l + 0.997f * a->hp_prev_y_l;
    a->hp_prev_x_l = in_l;
    a->hp_prev_y_l = yl;

    float yr = in_r - a->hp_prev_x_r + 0.997f * a->hp_prev_y_r;
    a->hp_prev_x_r = in_r;
    a->hp_prev_y_r = yr;

    int16_t sl = clamp_pcm(yl);
    int16_t sr = clamp_pcm(yr);

    int16_t ml = (sl < 0) ? (int16_t)(-(int)sl) : sl;
    int16_t mr = (sr < 0) ? (int16_t)(-(int)sr) : sr;
    int16_t mag = (ml > mr) ? ml : mr;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < CONTRA_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = sl;
        a->pcm_buf[idx + 1] = sr;
        a->pcm_count++;
    }
}

static void catchup_ym(ContraAudio *a, uint64_t target_snd_cyc) {
    if (target_snd_cyc <= a->last_ym_snd_cyc) {
        return;
    }
    uint64_t dsnd = target_snd_cyc - a->last_ym_snd_cyc;
    a->last_ym_snd_cyc = target_snd_cyc;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double snd_per_samp = CONTRA_SND_PER_SAMPLE * spd * ratio;
    double eff_out_rate = (double)CONTRA_AUDIO_RATE / (spd * ratio);

    a->sample_accum += (double)dsnd;
    while (a->sample_accum >= snd_per_samp) {
        a->sample_accum -= snd_per_samp;
        float l = 0.0f;
        float r = 0.0f;
        ym2151_render_stereo(&a->ym, CONTRA_YM_CLOCK_HZ, eff_out_rate, &l, &r);
        emit_sample(a, l, r);
    }
}

static uint8_t snd_hw_read(M6809CPU *c, uint16_t addr) {
    ContraAudio *a = (ContraAudio *)c->hw_ctx;
    if (addr == 0x0000u) {
        return a->sound_latch;
    }
    if (addr == 0x2000u || addr == 0x2001u) {
        catchup_ym(a, c->cycles);
        return ym2151_read(&a->ym, (uint8_t)(addr & 1u));
    }
    if (addr == 0x4000u) {
        m6809_set_irq(&a->snd_cpu, 0);
        return a->sound_latch;
    }
    return 0xFFu;
}

static void snd_hw_write(M6809CPU *c, uint16_t addr, uint8_t val) {
    ContraAudio *a = (ContraAudio *)c->hw_ctx;
    if (addr == 0x2000u || addr == 0x2001u) {
        catchup_ym(a, c->cycles);
        ym2151_write(&a->ym, (uint8_t)(addr & 1u), val);
        return;
    }
    if (addr == 0x4000u) {
        m6809_set_irq(&a->snd_cpu, 0);
    }
}

static void snd_attach(ContraAudio *a) {
    a->snd_cpu.bank_start   = 0u;
    a->snd_cpu.bank_end     = 0u;
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.ram_exec     = NULL;
    a->snd_cpu.hw_ctx       = a;
    a->snd_cpu.missing_path = NULL;

    /* MAME contra.cpp:630-638 sound_map */
    m6809_map_pages(&a->snd_cpu, 0x00u, 0x5Fu, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(&a->snd_cpu, 0x60u, 0x67u, M6809_PAGE_RAM, M6809_PAGE_RAM);
    m6809_map_pages(&a->snd_cpu, 0x68u, 0x7Fu, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(&a->snd_cpu, 0x80u, 0xFFu, M6809_PAGE_ROM, M6809_PAGE_ROM);
}

int contra_audio_load_roms(ContraAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "633e01.12a", a->rom, sizeof(a->rom))) {
        return 0;
    }
    ym2151_init_tables();
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    contra_audio_reset(a);
    return 1;
}

void contra_audio_reset(ContraAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(&a->snd_cpu.mem[0x8000], a->rom, sizeof(a->rom));
    snd_attach(a);
    m6809_reset(&a->snd_cpu);

    ym2151_reset(&a->ym);

    a->sound_latch       = 0x00u;
    a->last_main_cycles  = 0u;
    a->last_ym_snd_cyc   = 0u;
    a->sample_accum      = 0.0;
    a->hp_prev_x_l       = 0.0f;
    a->hp_prev_y_l       = 0.0f;
    a->hp_prev_x_r       = 0.0f;
    a->hp_prev_y_r       = 0.0f;
    a->pcm_count         = 0;
    a->drc_ratio         = 1.0;
    a->snd_irqs          = 0u;
    a->snd_missing       = 0u;
    a->samples_generated = 0u;
    a->peak_sample       = 0;
    contra_audio_clear_buffers_ctx(a);
}

void contra_audio_catchup_ctx(ContraAudio *a, uint64_t main_cycles) {
    if (!a || !a->enabled) {
        return;
    }
    if (main_cycles <= a->last_main_cycles) {
        return;
    }
    a->last_main_cycles = main_cycles;
    uint64_t target_snd = (uint64_t)((double)main_cycles * (CONTRA_SND_CLOCK_HZ / CONTRA_MAIN_CLOCK_HZ));

    if (a->snd_cpu.cycles < target_snd) {
        if (!a->snd_cpu.missing_hit) {
            contra_sound_m6809_run(&a->snd_cpu, target_snd);
            if (a->snd_cpu.missing_hit) {
                a->snd_missing++;
                fprintf(stderr, "[WARN] Contra sound MC6809 missing PC=0x%04X from 0x%04X\n",
                        (unsigned)a->snd_cpu.missing_key, (unsigned)a->snd_cpu.missing_from);
            }
        } else {
            a->snd_cpu.cycles = target_snd;
        }
        if (a->snd_cpu.cycles < target_snd) {
            a->snd_cpu.cycles = target_snd;
        }
    }

    catchup_ym(a, target_snd);
}

void contra_audio_latch_w(ContraAudio *a, uint64_t main_cycles, uint8_t val) {
    if (!a) return;
    contra_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
}

void contra_audio_irq_trigger(ContraAudio *a, uint64_t main_cycles) {
    if (!a) return;
    contra_audio_catchup_ctx(a, main_cycles);
    m6809_set_irq(&a->snd_cpu, 1);
    a->snd_irqs++;
}

void contra_audio_save(const ContraAudio *a, ContraAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->d = a->snd_cpu.d;
    out->x = a->snd_cpu.x; out->y = a->snd_cpu.y;
    out->u = a->snd_cpu.u; out->s = a->snd_cpu.s; out->pc = a->snd_cpu.pc;
    out->dp = a->snd_cpu.dp; out->cc = a->snd_cpu.cc;
    out->irq_line = a->snd_cpu.irq_line; out->irq_hold = a->snd_cpu.irq_hold;
    out->firq_line = a->snd_cpu.firq_line; out->firq_hold = a->snd_cpu.firq_hold;
    out->nmi_line = a->snd_cpu.nmi_line; out->nmi_asserted = a->snd_cpu.nmi_asserted;
    out->lds_encountered = a->snd_cpu.lds_encountered;
    out->sync_wait = a->snd_cpu.sync_wait; out->cwai_wait = a->snd_cpu.cwai_wait;
    out->snd_cycles = a->snd_cpu.cycles;
    memcpy(out->ram, &a->snd_cpu.mem[0x6000], sizeof(out->ram));
    out->ym = a->ym;
    out->sound_latch = a->sound_latch;
    out->last_main_cycles = a->last_main_cycles;
    out->last_ym_snd_cyc = a->last_ym_snd_cyc;
    out->sample_accum = a->sample_accum;
    out->hp_prev_x_l = a->hp_prev_x_l; out->hp_prev_y_l = a->hp_prev_y_l;
    out->hp_prev_x_r = a->hp_prev_x_r; out->hp_prev_y_r = a->hp_prev_y_r;
}

void contra_audio_restore(ContraAudio *a, const ContraAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(&a->snd_cpu.mem[0x8000], a->rom, sizeof(a->rom));
    memcpy(&a->snd_cpu.mem[0x6000], in->ram, sizeof(in->ram));
    a->snd_cpu.d = in->d;
    a->snd_cpu.x = in->x; a->snd_cpu.y = in->y;
    a->snd_cpu.u = in->u; a->snd_cpu.s = in->s; a->snd_cpu.pc = in->pc;
    a->snd_cpu.dp = in->dp; a->snd_cpu.cc = in->cc;
    a->snd_cpu.irq_line = in->irq_line; a->snd_cpu.irq_hold = in->irq_hold;
    a->snd_cpu.firq_line = in->firq_line; a->snd_cpu.firq_hold = in->firq_hold;
    a->snd_cpu.nmi_line = in->nmi_line; a->snd_cpu.nmi_asserted = in->nmi_asserted;
    a->snd_cpu.lds_encountered = in->lds_encountered;
    a->snd_cpu.sync_wait = in->sync_wait; a->snd_cpu.cwai_wait = in->cwai_wait;
    a->snd_cpu.cycles = in->snd_cycles;
    snd_attach(a);

    a->ym = in->ym;
    a->sound_latch = in->sound_latch;
    a->last_main_cycles = in->last_main_cycles;
    a->last_ym_snd_cyc = in->last_ym_snd_cyc;
    a->sample_accum = in->sample_accum;
    a->hp_prev_x_l = in->hp_prev_x_l; a->hp_prev_y_l = in->hp_prev_y_l;
    a->hp_prev_x_r = in->hp_prev_x_r; a->hp_prev_y_r = in->hp_prev_y_r;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    contra_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int contra_audio_open_waveout(ContraAudio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = CONTRA_AUDIO_RATE;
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
    for (int i = 0; i < CONTRA_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(CONTRA_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void contra_audio_close_waveout(ContraAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < CONTRA_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void contra_audio_clear_buffers_ctx(ContraAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < CONTRA_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void contra_audio_submit_ctx(ContraAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < CONTRA_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % CONTRA_WAVEOUT_BUFS;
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
        int chunk = (remain > CONTRA_WAVEOUT_SAMPLES) ? CONTRA_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % CONTRA_WAVEOUT_BUFS;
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
int  contra_audio_open_waveout(ContraAudio *a) { (void)a; return 0; }
void contra_audio_close_waveout(ContraAudio *a) { (void)a; }
void contra_audio_clear_buffers_ctx(ContraAudio *a) { a->pcm_count = 0; }
void contra_audio_submit_ctx(ContraAudio *a) { a->pcm_count = 0; }
#endif

/* Driver-level global wrappers */
int  contra_audio_open(void)            { return g_audio_ctx ? contra_audio_open_waveout(g_audio_ctx) : 0; }
void contra_audio_close(void)           { if (g_audio_ctx) contra_audio_close_waveout(g_audio_ctx); }
void contra_audio_set_muted(int muted)  { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  contra_audio_is_muted(void)        { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void contra_audio_clear_buffers(void)   { if (g_audio_ctx) contra_audio_clear_buffers_ctx(g_audio_ctx); }
void contra_audio_catchup(uint64_t cyc) { if (g_audio_ctx) contra_audio_catchup_ctx(g_audio_ctx, cyc); }
void contra_audio_submit(void)          { if (g_audio_ctx) contra_audio_submit_ctx(g_audio_ctx); }
void contra_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

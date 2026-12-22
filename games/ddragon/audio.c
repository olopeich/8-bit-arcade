#include "audio.h"
#include "m6809_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Double Dragon audio clocks from MAME ddragon.cpp:937-986:
 *   Main HD6309E E-clock  = 3.0 MHz (MAIN_CLOCK / 4, divider 1)
 *   Sound MC6809 E-clock  = 1.5 MHz (MAIN_CLOCK / 2, divider 4 => exact 1:2 with Main)
 *   YM2151 (OPM)          = 3.579545 MHz (FIRQ -> Sound MC6809)
 *   MSM5205 x 2           = 12 MHz / 32 = 375 kHz, S48_4B => 7812.5 Hz VCK (192 Sound-E-cycles)
 */
#define DDRAGON_MAIN_CLOCK_HZ       3000000.0
#define DDRAGON_YM_CLOCK_HZ         3579545.0
#define DDRAGON_MAIN_CYC_PER_SAMPLE (DDRAGON_MAIN_CLOCK_HZ / (double)DDRAGON_AUDIO_RATE)
#define DDRAGON_SND_CYC_PER_VCK     192.0

static DdragonAudio *g_audio_ctx = NULL;

void ddragon_audio_bind(DdragonAudio *a) {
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

static void emit_sample(DdragonAudio *a, float raw) {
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

    if (!a->muted && a->pcm_count < DDRAGON_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

static void update_ym_firq(DdragonAudio *a) {
    uint8_t active = ym2151_irq_active(&a->ym) ? 1u : 0u;
    if (active && !a->prev_firq) {
        a->snd_firqs++;
    }
    a->prev_firq = active;
    m6809_set_firq(&a->snd_cpu, active);
}

static void ddragon_adpcm_w(DdragonAudio *a, uint8_t offset, uint8_t data) {
    /* MAME ddragon.cpp:393-417 */
    int chip = (int)(offset & 1u);
    switch (offset >> 1) {
        case 3: /* stop / reset */
            a->adpcm_idle[chip] = 1u;
            a->adpcm_data[chip] = -1;
            msm5205_reset_w(&a->adpcm[chip], 1u);
            break;
        case 2: /* start pos */
            a->adpcm_pos[chip] = (uint32_t)(data & 0x7Fu) << 9;
            break;
        case 1: /* end pos */
            a->adpcm_end[chip] = (uint32_t)(data & 0x7Fu) << 9;
            break;
        case 0: /* start / unreset */
            a->adpcm_idle[chip] = 0u;
            a->adpcm_data[chip] = -1;
            msm5205_reset_w(&a->adpcm[chip], 0u);
            a->adpcm_starts++;
            break;
        default:
            break;
    }
}

static void adpcm_vck_tick(DdragonAudio *a) {
    for (int chip = 0; chip < 2; chip++) {
        if (a->adpcm[chip].reset) {
            msm5205_step_adpcm(&a->adpcm[chip]);
            continue;
        }
        if (a->adpcm_pos[chip] >= a->adpcm_end[chip] || a->adpcm_pos[chip] >= 0x10000u) {
            a->adpcm_idle[chip] = 1u;
            a->adpcm_data[chip] = -1;
            msm5205_reset_w(&a->adpcm[chip], 1u);
            msm5205_step_adpcm(&a->adpcm[chip]);
        } else if (a->adpcm_data[chip] != -1) {
            msm5205_data_w(&a->adpcm[chip], (uint8_t)(a->adpcm_data[chip] & 0x0F));
            a->adpcm_data[chip] = -1;
            msm5205_step_adpcm(&a->adpcm[chip]);
            a->adpcm_steps++;
        } else {
            a->adpcm_data[chip] = (int16_t)a->adpcm_rom[chip][a->adpcm_pos[chip]++];
            msm5205_data_w(&a->adpcm[chip], (uint8_t)(a->adpcm_data[chip] >> 4));
            msm5205_step_adpcm(&a->adpcm[chip]);
            a->adpcm_steps++;
        }
    }
}

static uint8_t snd_hw_read(M6809CPU *c, uint16_t addr) {
    DdragonAudio *a = (DdragonAudio *)c->hw_ctx;
    if (addr == 0x1000u) {
        m6809_set_irq(&a->snd_cpu, 0);
        return a->sound_latch;
    }
    if (addr == 0x1800u) {
        return (uint8_t)((a->adpcm_idle[0] ? 1u : 0u) | (a->adpcm_idle[1] ? 2u : 0u));
    }
    if (addr == 0x2800u || addr == 0x2801u) {
        return ym2151_read(&a->ym, (uint8_t)(addr & 1u));
    }
    return 0xFFu;
}

static void snd_hw_write(M6809CPU *c, uint16_t addr, uint8_t val) {
    DdragonAudio *a = (DdragonAudio *)c->hw_ctx;
    if (addr == 0x2800u || addr == 0x2801u) {
        ym2151_write(&a->ym, (uint8_t)(addr & 1u), val);
        update_ym_firq(a);
        return;
    }
    if (addr >= 0x3800u && addr <= 0x3807u) {
        ddragon_adpcm_w(a, (uint8_t)(addr & 7u), val);
        return;
    }
}

static void snd_attach(DdragonAudio *a) {
    a->snd_cpu.bank_start   = 0u;
    a->snd_cpu.bank_end     = 0u;
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.ram_exec     = NULL;
    a->snd_cpu.hw_ctx       = a;
    a->snd_cpu.missing_path = NULL;

    /* MAME ddragon.cpp:571-579 ddragon_sound_map */
    m6809_map_pages(&a->snd_cpu, 0x00u, 0x0Fu, M6809_PAGE_RAM, M6809_PAGE_RAM);
    m6809_map_pages(&a->snd_cpu, 0x10u, 0x7Fu, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(&a->snd_cpu, 0x80u, 0xFFu, M6809_PAGE_ROM, M6809_PAGE_ROM);
}

static void clear_buffers_ctx(DdragonAudio *a);

int ddragon_audio_load_roms(DdragonAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "21j-0-1", a->rom, sizeof(a->rom))) {
        return 0;
    }
    if (!load_exact(rom_dir, "21j-6", a->adpcm_rom[0], sizeof(a->adpcm_rom[0]))) {
        return 0;
    }
    if (!load_exact(rom_dir, "21j-7", a->adpcm_rom[1], sizeof(a->adpcm_rom[1]))) {
        return 0;
    }
    ym2151_init_tables();
    msm5205_init_tables();
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    ddragon_audio_reset(a);
    return 1;
}

void ddragon_audio_reset(DdragonAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(&a->snd_cpu.mem[0x8000], a->rom, sizeof(a->rom));
    snd_attach(a);
    m6809_reset(&a->snd_cpu);

    ym2151_reset(&a->ym);
    for (int i = 0; i < 2; i++) {
        msm5205_reset(&a->adpcm[i]);
        msm5205_playmode_w(&a->adpcm[i], 0x05u); /* S48_4B: s1=1, s2=0, 4-bit */
        msm5205_reset_w(&a->adpcm[i], 1u);
        a->adpcm_pos[i]  = 0u;
        a->adpcm_end[i]  = 0u;
        a->adpcm_idle[i] = 1u;
        a->adpcm_data[i] = -1;
    }

    a->sound_latch       = 0x00u;
    a->prev_firq         = 0u;
    a->last_main_cycles  = 0u;
    a->next_sample_cyc   = DDRAGON_MAIN_CYC_PER_SAMPLE;
    a->next_vck_cyc      = DDRAGON_SND_CYC_PER_VCK;
    a->hp_prev_x         = 0.0f;
    a->hp_prev_y         = 0.0f;
    a->pcm_count         = 0;
    a->drc_ratio         = 1.0;
    a->snd_irqs          = 0u;
    a->snd_firqs         = 0u;
    a->snd_missing       = 0u;
    a->adpcm_starts      = 0u;
    a->adpcm_steps       = 0u;
    a->samples_generated = 0u;
    a->peak_sample       = 0;
    clear_buffers_ctx(a);
}

static void step_snd_cpu(DdragonAudio *a, uint64_t snd_target) {
    if (!a->snd_cpu.missing_hit && a->snd_cpu.cycles < snd_target) {
        ddragon_sound_m6809_run(&a->snd_cpu, snd_target);
        if (a->snd_cpu.missing_hit) {
            a->snd_missing++;
            fprintf(stderr, "[WARN] Double Dragon sound MC6809 missing PC=0x%04X from 0x%04X\n",
                    (unsigned)a->snd_cpu.missing_key, (unsigned)a->snd_cpu.missing_from);
        }
    }
    if (a->snd_cpu.cycles < snd_target) {
        a->snd_cpu.cycles = snd_target;
    }
}

void ddragon_audio_catchup_ctx(DdragonAudio *a, uint64_t main_cycles) {
    if (!a || !a->enabled) {
        return;
    }
    if (main_cycles <= a->last_main_cycles) {
        return;
    }
    a->last_main_cycles = main_cycles;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = DDRAGON_MAIN_CYC_PER_SAMPLE * spd * ratio;
    double eff_out_rate = (double)DDRAGON_AUDIO_RATE / ratio;

    while (a->next_sample_cyc <= (double)main_cycles) {
        double snd_cyc = a->next_sample_cyc * 0.5;
        step_snd_cpu(a, (uint64_t)snd_cyc);

        while (a->next_vck_cyc <= snd_cyc) {
            adpcm_vck_tick(a);
            a->next_vck_cyc += DDRAGON_SND_CYC_PER_VCK;
        }

        float fm = ym2151_render_sample(&a->ym, DDRAGON_YM_CLOCK_HZ, eff_out_rate);
        update_ym_firq(a);
        float v0 = msm5205_output(&a->adpcm[0]);
        float v1 = msm5205_output(&a->adpcm[1]);
        float raw = fm * 0.75f + (v0 + v1) * 0.25f;
        emit_sample(a, raw);

        a->next_sample_cyc += cyc_per_samp;
    }

    double snd_end = (double)main_cycles * 0.5;
    while (a->next_vck_cyc <= snd_end) {
        adpcm_vck_tick(a);
        a->next_vck_cyc += DDRAGON_SND_CYC_PER_VCK;
    }
    step_snd_cpu(a, (uint64_t)snd_end);
}

void ddragon_audio_write_latch(DdragonAudio *a, uint8_t val, uint64_t main_cycles) {
    if (!a) return;
    ddragon_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
    a->snd_irqs++;
    m6809_set_irq(&a->snd_cpu, 1);
}

void ddragon_audio_save(const DdragonAudio *a, DdragonAudioSave *out) {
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
    out->ym = a->ym;
    for (int i = 0; i < 2; i++) {
        out->adpcm[i]      = a->adpcm[i];
        out->adpcm_pos[i]  = a->adpcm_pos[i];
        out->adpcm_end[i]  = a->adpcm_end[i];
        out->adpcm_idle[i] = a->adpcm_idle[i];
        out->adpcm_data[i] = a->adpcm_data[i];
    }
    out->sound_latch      = a->sound_latch;
    out->last_main_cycles = a->last_main_cycles;
    out->next_sample_cyc  = a->next_sample_cyc;
    out->next_vck_cyc     = a->next_vck_cyc;
    out->hp_prev_x        = a->hp_prev_x;
    out->hp_prev_y        = a->hp_prev_y;
}

void ddragon_audio_load(DdragonAudio *a, const DdragonAudioSave *in) {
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

    a->ym = in->ym;
    for (int i = 0; i < 2; i++) {
        a->adpcm[i]      = in->adpcm[i];
        a->adpcm_pos[i]  = in->adpcm_pos[i];
        a->adpcm_end[i]  = in->adpcm_end[i];
        a->adpcm_idle[i] = in->adpcm_idle[i];
        a->adpcm_data[i] = in->adpcm_data[i];
    }
    a->sound_latch      = in->sound_latch;
    a->prev_firq        = ym2151_irq_active(&a->ym) ? 1u : 0u;
    a->last_main_cycles = in->last_main_cycles;
    a->next_sample_cyc  = in->next_sample_cyc;
    a->next_vck_cyc     = in->next_vck_cyc;
    a->hp_prev_x        = in->hp_prev_x;
    a->hp_prev_y        = in->hp_prev_y;
    a->pcm_count        = 0;
    a->drc_ratio        = 1.0;
    clear_buffers_ctx(a);
}

#ifdef _WIN32
static int open_waveout_ctx(DdragonAudio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = DDRAGON_AUDIO_RATE;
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
    for (int i = 0; i < DDRAGON_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(DDRAGON_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

static void close_waveout_ctx(DdragonAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < DDRAGON_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

static void clear_buffers_ctx(DdragonAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < DDRAGON_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

static void submit_ctx(DdragonAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < DDRAGON_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % DDRAGON_WAVEOUT_BUFS;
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
        int chunk = (remain > DDRAGON_WAVEOUT_SAMPLES) ? DDRAGON_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % DDRAGON_WAVEOUT_BUFS;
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
static int  open_waveout_ctx(DdragonAudio *a) { (void)a; return 0; }
static void close_waveout_ctx(DdragonAudio *a) { (void)a; }
static void clear_buffers_ctx(DdragonAudio *a) { a->pcm_count = 0; }
static void submit_ctx(DdragonAudio *a) { a->pcm_count = 0; }
#endif

/* Driver-level global wrappers */
int  ddragon_audio_open(void)            { return g_audio_ctx ? open_waveout_ctx(g_audio_ctx) : 0; }
void ddragon_audio_close(void)           { if (g_audio_ctx) close_waveout_ctx(g_audio_ctx); }
void ddragon_audio_set_muted(int muted)  { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  ddragon_audio_is_muted(void)        { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void ddragon_audio_clear_buffers(void)   { if (g_audio_ctx) clear_buffers_ctx(g_audio_ctx); }
void ddragon_audio_catchup(uint64_t cyc) { if (g_audio_ctx) ddragon_audio_catchup_ctx(g_audio_ctx, cyc); }
void ddragon_audio_submit(void)          { if (g_audio_ctx) submit_ctx(g_audio_ctx); }
void ddragon_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

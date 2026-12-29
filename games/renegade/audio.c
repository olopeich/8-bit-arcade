#include "audio.h"
#include "m6809_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Renegade (Technos Japan 1986) audio clocks from MAME renegade.cpp:695-765:
 *   Main MOS 6502        = 12 MHz / 8 = 1.500 MHz
 *   Sound MC6809 E-clock = 6 MHz / 4  = 1.500 MHz (exact 1:1 with Main 6502)
 *   YM3526 (OPL1)        = 12 MHz / 4 = 3.000 MHz (internal rate = 3M/72 = 41,666.67 Hz => 36 E-cycles/sample)
 *   OKI MSM5205          = 12 MHz / 32 = 375 kHz (S48_4B = 7812.5 Hz = 192 cyc, S96_4B = 3906.25 Hz = 384 cyc)
 */
#define RENEGADE_MAIN_CLOCK_HZ  1500000.0
#define RENEGADE_YM_CLOCK_HZ    3000000u
#define RENEGADE_CYC_PER_YM     36.0
#define RENEGADE_CYC_PER_SAMPLE (RENEGADE_MAIN_CLOCK_HZ / (double)RENEGADE_AUDIO_RATE)

static RenegadeAudio *g_audio_ctx = NULL;

void renegade_audio_bind(RenegadeAudio *a) {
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

static void emit_sample(RenegadeAudio *a, float raw) {
    /* 1st-order DC-blocking high-pass filter (~20 Hz at 44.1 kHz) */
    float y = raw - a->hp_prev_x + 0.997f * a->hp_prev_y;
    a->hp_prev_x = raw;
    a->hp_prev_y = y;

    float scaled = y * 30000.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < RENEGADE_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

static void update_ym_firq(RenegadeAudio *a) {
    uint8_t active = ym3526_irq_active(&a->ym) ? 1u : 0u;
    if (active && !a->prev_firq) {
        a->snd_firqs++;
    }
    a->prev_firq = active;
    m6809_set_firq(&a->snd_cpu, active);
}

static void adpcm_start_w(RenegadeAudio *a) {
    msm5205_reset_w(&a->msm, 0u);
    a->adpcm_playing = 1u;
    m6809_set_nmi(&a->snd_cpu, 0u);
    a->adpcm_starts++;
}

static void adpcm_addr_w(RenegadeAudio *a, uint8_t data) {
    /* MAME renegade.cpp:360-380 */
    uint32_t base = 0u;
    switch (data & 0x1Cu) {
        case 0x18u: base = 0x00000u * 2u; break; /* ic33 */
        case 0x14u: base = 0x08000u * 2u; break; /* ic32 */
        case 0x0Cu: base = 0x10000u * 2u; break; /* ic31 */
        default:
            a->adpcm_pos = 0u;
            a->adpcm_end = 0u;
            return;
    }
    a->adpcm_pos = base | ((uint32_t)(data & 0x03u) * 0x2000u * 2u);
    a->adpcm_end = a->adpcm_pos + 0x2000u * 2u;
    /* bit 5: 1 = S48_4B (8 kHz, prescaler 48), 0 = S96_4B (4 kHz, prescaler 96) */
    msm5205_playmode_w(&a->msm, (data & 0x20u) ? 0x05u : 0x04u);
}

static void adpcm_stop_w(RenegadeAudio *a) {
    msm5205_reset_w(&a->msm, 1u);
    a->adpcm_playing = 0u;
    m6809_set_nmi(&a->snd_cpu, 1u);
}

static void adpcm_vck_tick(RenegadeAudio *a) {
    if (!a->adpcm_playing) {
        return;
    }
    if (a->adpcm_pos >= a->adpcm_end) {
        msm5205_reset_w(&a->msm, 1u);
        a->adpcm_playing = 0u;
        m6809_set_nmi(&a->snd_cpu, 1u);
    } else {
        uint32_t byte_off = a->adpcm_pos >> 1;
        uint8_t byte = (byte_off < sizeof(a->adpcm_rom)) ? a->adpcm_rom[byte_off] : 0u;
        uint8_t nib = (a->adpcm_pos & 1u) ? (uint8_t)(byte & 0x0Fu) : (uint8_t)(byte >> 4);
        msm5205_data_w(&a->msm, nib);
        msm5205_step_adpcm(&a->msm);
        a->adpcm_pos++;
        a->adpcm_steps++;
    }
}

static uint8_t snd_hw_read(M6809CPU *c, uint16_t addr) {
    RenegadeAudio *a = (RenegadeAudio *)c->hw_ctx;
    if (addr < 0x1000u) {
        return c->mem[addr];
    }
    if (addr >= 0x1000u && addr <= 0x17FFu) {
        m6809_set_irq(&a->snd_cpu, 0u);
        return a->sound_latch;
    }
    if (addr >= 0x2800u && addr <= 0x2FFFu) {
        if ((addr & 1u) == 0u) {
            return ym3526_read_status(&a->ym);
        }
        return 0xFFu;
    }
    if (addr >= 0x8000u) {
        return c->mem[addr];
    }
    return 0xFFu;
}

static void snd_hw_write(M6809CPU *c, uint16_t addr, uint8_t val) {
    RenegadeAudio *a = (RenegadeAudio *)c->hw_ctx;
    if (addr < 0x1000u) {
        c->mem[addr] = val;
        return;
    }
    if (addr >= 0x1800u && addr <= 0x1FFFu) {
        adpcm_start_w(a);
        return;
    }
    if (addr >= 0x2000u && addr <= 0x27FFu) {
        adpcm_addr_w(a, val);
        return;
    }
    if (addr >= 0x2800u && addr <= 0x2FFFu) {
        if ((addr & 1u) == 0u) {
            ym3526_write_addr(&a->ym, val);
        } else {
            ym3526_write_data(&a->ym, val);
            update_ym_firq(a);
        }
        return;
    }
    if (addr >= 0x3000u && addr <= 0x37FFu) {
        adpcm_stop_w(a);
        return;
    }
}

static void snd_attach(RenegadeAudio *a) {
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.hw_ctx       = a;
    a->snd_cpu.missing_path = NULL;
    m6809_map_pages(&a->snd_cpu, 0x00u, 0x0Fu, M6809_PAGE_RAM, M6809_PAGE_RAM);
    m6809_map_pages(&a->snd_cpu, 0x10u, 0x7Fu, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(&a->snd_cpu, 0x80u, 0xFFu, M6809_PAGE_ROM, M6809_PAGE_ROM);
}

int renegade_audio_load_roms(RenegadeAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "n0-5.ic13", a->rom, sizeof(a->rom))) return 0;
    if (!load_exact(rom_dir, "n3-5.ic33", &a->adpcm_rom[0x00000u], 0x8000u)) return 0;
    if (!load_exact(rom_dir, "n4-5.ic32", &a->adpcm_rom[0x08000u], 0x8000u)) return 0;
    if (!load_exact(rom_dir, "n5-5.ic31", &a->adpcm_rom[0x10000u], 0x8000u)) return 0;

    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    renegade_audio_reset(a);
    return 1;
}

void renegade_audio_reset(RenegadeAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(&a->snd_cpu.mem[0x8000u], a->rom, sizeof(a->rom));
    snd_attach(a);
    m6809_reset(&a->snd_cpu);
    ym3526_init(&a->ym, RENEGADE_YM_CLOCK_HZ);
    msm5205_reset(&a->msm);
    msm5205_reset_w(&a->msm, 1u);

    /* Match MAME renegade.cpp:735 */
    a->adpcm_pos     = 0u;
    a->adpcm_end     = 0u;
    a->adpcm_playing = 0u;
    m6809_set_nmi(&a->snd_cpu, 1u);

    a->sound_latch      = 0u;
    a->prev_firq        = 0u;
    a->last_main_cycles = 0u;
    a->next_ym_cyc      = RENEGADE_CYC_PER_YM;
    a->next_sample_cyc  = RENEGADE_CYC_PER_SAMPLE;
    a->next_vck_cyc     = 192.0;
    a->hp_prev_x        = 0.0f;
    a->hp_prev_y        = 0.0f;
    a->pcm_count        = 0;
    a->drc_ratio        = 1.0;
    a->snd_irqs         = 0u;
    a->snd_firqs        = 0u;
    a->snd_missing      = 0u;
    a->adpcm_starts     = 0u;
    a->adpcm_steps      = 0u;
    a->samples_generated = 0u;
    a->peak_sample      = 0;
    renegade_audio_clear_buffers_ctx(a);
}

void renegade_audio_catchup_ctx(RenegadeAudio *a, uint64_t main_cycles) {
    if (!a || !a->enabled || main_cycles <= a->last_main_cycles) {
        return;
    }
    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = RENEGADE_CYC_PER_SAMPLE * spd * ratio;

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

        if (a->snd_cpu.cycles < target) {
            if (!a->snd_cpu.missing_hit) {
                renegade_sound_m6809_run(&a->snd_cpu, target);
                if (a->snd_cpu.missing_hit) {
                    a->snd_missing++;
                    fprintf(stderr, "[WARN] Renegade sound 6809 missing PC=0x%04X from 0x%04X\n",
                            (unsigned)a->snd_cpu.missing_key, (unsigned)a->snd_cpu.missing_from);
                }
            } else {
                a->snd_cpu.cycles = target;
            }
            if (a->snd_cpu.cycles < target) {
                a->snd_cpu.cycles = target;
            }
        }
        a->last_main_cycles = target;

        while ((double)a->last_main_cycles >= a->next_ym_cyc) {
            ym3526_step_sample(&a->ym);
            update_ym_firq(a);
            a->next_ym_cyc += RENEGADE_CYC_PER_YM;
        }
        while ((double)a->last_main_cycles >= a->next_vck_cyc) {
            adpcm_vck_tick(a);
            int p = msm5205_prescaler(&a->msm);
            a->next_vck_cyc += (p == 48) ? 192.0 : 384.0;
        }
        while ((double)a->last_main_cycles >= a->next_sample_cyc) {
            float ym_f  = (float)a->ym.last_sample * (1.0f / 32768.0f);
            float pcm_f = msm5205_output(&a->msm) * 0.65f;
            emit_sample(a, ym_f * 0.85f + pcm_f);
            a->next_sample_cyc += cyc_per_samp;
        }
    }
}

void renegade_audio_latch_w(RenegadeAudio *a, uint64_t main_cycles, uint8_t val) {
    if (!a) return;
    renegade_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
    m6809_set_irq(&a->snd_cpu, 1u);
    a->snd_irqs++;
}

void renegade_audio_save(const RenegadeAudio *a, RenegadeAudioSave *out) {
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
    out->ym               = a->ym;
    out->msm              = a->msm;
    out->adpcm_pos        = a->adpcm_pos;
    out->adpcm_end        = a->adpcm_end;
    out->adpcm_playing    = a->adpcm_playing;
    out->sound_latch      = a->sound_latch;
    out->prev_firq        = a->prev_firq;
    out->last_main_cycles = a->last_main_cycles;
    out->next_ym_cyc      = a->next_ym_cyc;
    out->next_sample_cyc  = a->next_sample_cyc;
    out->next_vck_cyc     = a->next_vck_cyc;
    out->hp_prev_x        = a->hp_prev_x;
    out->hp_prev_y        = a->hp_prev_y;
}

void renegade_audio_restore(RenegadeAudio *a, const RenegadeAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, in->ram, sizeof(in->ram));
    memcpy(&a->snd_cpu.mem[0x8000u], a->rom, sizeof(a->rom));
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
    a->ym               = in->ym;
    a->msm              = in->msm;
    a->adpcm_pos        = in->adpcm_pos;
    a->adpcm_end        = in->adpcm_end;
    a->adpcm_playing    = in->adpcm_playing;
    a->sound_latch      = in->sound_latch;
    a->prev_firq        = in->prev_firq;
    a->last_main_cycles = in->last_main_cycles;
    a->next_ym_cyc      = in->next_ym_cyc;
    a->next_sample_cyc  = in->next_sample_cyc;
    a->next_vck_cyc     = in->next_vck_cyc;
    a->hp_prev_x        = in->hp_prev_x;
    a->hp_prev_y        = in->hp_prev_y;
    a->pcm_count        = 0;
    a->drc_ratio        = 1.0;
    renegade_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int renegade_audio_open_waveout(RenegadeAudio *a) {
    if (a->waveout_open) return 1;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = RENEGADE_AUDIO_RATE;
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
    for (int i = 0; i < RENEGADE_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(RENEGADE_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void renegade_audio_close_waveout(RenegadeAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < RENEGADE_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void renegade_audio_clear_buffers_ctx(RenegadeAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < RENEGADE_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void renegade_audio_submit_ctx(RenegadeAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < RENEGADE_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % RENEGADE_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > RENEGADE_WAVEOUT_SAMPLES) ? RENEGADE_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % RENEGADE_WAVEOUT_BUFS;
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
int  renegade_audio_open_waveout(RenegadeAudio *a) { (void)a; return 0; }
void renegade_audio_close_waveout(RenegadeAudio *a) { (void)a; }
void renegade_audio_clear_buffers_ctx(RenegadeAudio *a) { a->pcm_count = 0; }
void renegade_audio_submit_ctx(RenegadeAudio *a) { a->pcm_count = 0; }
#endif

int  renegade_audio_open(void)            { return g_audio_ctx ? renegade_audio_open_waveout(g_audio_ctx) : 0; }
void renegade_audio_close(void)           { if (g_audio_ctx) renegade_audio_close_waveout(g_audio_ctx); }
void renegade_audio_set_muted(int muted)  { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  renegade_audio_is_muted(void)        { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void renegade_audio_clear_buffers(void)   { if (g_audio_ctx) renegade_audio_clear_buffers_ctx(g_audio_ctx); }
void renegade_audio_catchup(uint64_t cyc) { if (g_audio_ctx) renegade_audio_catchup_ctx(g_audio_ctx, cyc); }
void renegade_audio_submit(void)          { if (g_audio_ctx) renegade_audio_submit_ctx(g_audio_ctx); }
void renegade_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

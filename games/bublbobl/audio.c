#include "audio.h"
#include "z80_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Bubble Bobble clocks from MAME taito/bublbobl.cpp:
 *   MAIN_XTAL = 24,000,000 Hz
 *   Main Z80  = 24 MHz / 4 = 6,000,000 Hz
 *   Sound Z80 = 24 MHz / 8 = 3,000,000 Hz (0.5x main)
 *   YM2203    = 24 MHz / 8 = 3,000,000 Hz (route gain 0.25)
 *   YM3526    = 24 MHz / 8 = 3,000,000 Hz (internal = 3M / 72 = 41,666.67 Hz => 144.0 main cyc/tick, route gain 0.50)
 */
#define BUBLBOBL_MAIN_CLOCK_HZ   6000000.0
#define BUBLBOBL_SND_CLOCK_HZ    3000000.0
#define BUBLBOBL_YM2203_CLOCK_HZ 3000000.0
#define BUBLBOBL_YM3526_CLOCK_HZ 3000000u
#define BUBLBOBL_SND_RATIO       (BUBLBOBL_SND_CLOCK_HZ / BUBLBOBL_MAIN_CLOCK_HZ)
#define BUBLBOBL_CYC_PER_YM3526  144.0
#define BUBLBOBL_CYC_PER_SAMPLE  (BUBLBOBL_MAIN_CLOCK_HZ / (double)BUBLBOBL_AUDIO_RATE)

#define BUBLBOBL_OUT_GAIN        1.00f
#define BUBLBOBL_HP_R            0.998f

static BublboblAudio *g_audio = NULL;

void bublbobl_audio_bind(BublboblAudio *a) {
    g_audio = a;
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

static void update_sound_nmi(BublboblAudio *a) {
    uint8_t new_nmi = (a->sound_nmi_enable && a->main_to_sound_pending) ? 1u : 0u;
    if (new_nmi && !a->sound_nmi_prev) {
        a->snd_cpu.nmi_pending = 1u;
        a->snd_nmis++;
    }
    a->sound_nmi_prev = new_nmi;
}

static void update_sound_irq(BublboblAudio *a) {
    uint8_t active = (ym2203_irq_active(&a->ym2203) || ym3526_irq_active(&a->ym3526)) ? 1u : 0u;
    if (active && !a->prev_irq) {
        a->snd_irqs++;
    }
    a->prev_irq = active;
    a->snd_cpu.irq_vec = 0x0038u;
    a->snd_cpu.irq_pending = active;
}

static void emit_sample(BublboblAudio *a, float raw) {
    float y = raw - a->hp_prev_x + BUBLBOBL_HP_R * a->hp_prev_y;
    a->hp_prev_x = raw;
    a->hp_prev_y = y;

    float scaled = y * BUBLBOBL_OUT_GAIN * 32768.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) a->peak_sample = mag;
    a->samples_generated++;

    if (!a->muted && a->pcm_count < BUBLBOBL_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

static uint8_t snd_hw_read(Z80CPU *c, uint16_t addr) {
    BublboblAudio *a = (BublboblAudio *)c->user;
    if (addr >= 0x9000u && addr <= 0x9FFFu) {
        return ym2203_read(&a->ym2203, (uint8_t)(addr & 1u));
    }
    if (addr >= 0xA000u && addr <= 0xAFFFu) {
        return ym3526_read_status(&a->ym3526);
    }
    if (addr >= 0xB000u && addr <= 0xBFFFu) {
        uint8_t sel = (uint8_t)(addr & 3u);
        if (sel == 0u) {
            a->main_to_sound_pending = 0u;
            update_sound_nmi(a);
            return a->main_to_sound;
        }
        if (sel == 1u) {
            uint8_t ret = 0xFCu;
            if (a->main_to_sound_pending) ret |= 0x02u;
            if (a->sound_to_main_pending) ret |= 0x01u;
            return ret;
        }
        return 0xFFu;
    }
    /* 0xE000..0xFFFF: diagnostic ROM socket (unpopulated -> open bus) */
    return 0xFFu;
}

static void snd_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    BublboblAudio *a = (BublboblAudio *)c->user;
    if (addr >= 0x9000u && addr <= 0x9FFFu) {
        ym2203_write(&a->ym2203, (uint8_t)(addr & 1u), val);
        if (addr & 1u) a->ym2203_writes++;
        update_sound_irq(a);
        return;
    }
    if (addr >= 0xA000u && addr <= 0xAFFFu) {
        if ((addr & 1u) == 0u) {
            ym3526_write_addr(&a->ym3526, val);
        } else {
            ym3526_write_data(&a->ym3526, val);
            a->ym3526_writes++;
            update_sound_irq(a);
        }
        return;
    }
    if (addr >= 0xB000u && addr <= 0xBFFFu) {
        uint8_t sel = (uint8_t)(addr & 3u);
        if (sel == 0u) {
            a->sound_to_main = val;
            a->sound_to_main_pending = 1u;
        } else if (sel == 1u) {
            a->sound_nmi_enable = 1u;
            update_sound_nmi(a);
        } else if (sel == 2u) {
            a->sound_nmi_enable = 0u;
            update_sound_nmi(a);
        }
    }
}

static void snd_attach(BublboblAudio *a) {
    a->snd_cpu.user         = a;
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.port_read    = NULL;
    a->snd_cpu.port_write   = NULL;
    a->snd_cpu.ram_exec     = NULL;
    a->snd_cpu.missing_path = "faltantes_bublbobl_snd.txt";

    memset(a->snd_cpu.page_flags, Z80_PAGE_HW, sizeof(a->snd_cpu.page_flags));
    z80_set_pages(&a->snd_cpu, 0x0000u, 0x7FFFu, Z80_PAGE_ROM);
    z80_set_pages(&a->snd_cpu, 0x8000u, 0x8FFFu, Z80_PAGE_RAM);
}

int bublbobl_audio_load_roms(BublboblAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "a78-07.46", a->rom, sizeof(a->rom))) return 0;
    ym2203_init_tables();
    a->speed_ratio = 1.0;
    a->drc_ratio = 1.0;
    bublbobl_audio_bind(a);
    bublbobl_audio_reset(a);
    return 1;
}

static void apply_common_sreset(BublboblAudio *a, int asserted) {
    uint8_t st = asserted ? 1u : 0u;
    if (st && !a->sreset_old) {
        ym2203_reset(&a->ym2203);
        ym3526_init(&a->ym3526, BUBLBOBL_YM3526_CLOCK_HZ);
        a->snd_cpu.irq_pending = 0u;
        a->prev_irq = 0u;
        a->sound_to_main_pending = 0u;
        a->sound_nmi_enable = 0u;
        a->sound_nmi_prev = 0u;
        uint64_t cur = a->snd_cpu.cycles;
        z80_reset(&a->snd_cpu);
        a->snd_cpu.cycles = cur;
        a->snd_cpu.im = 1u;
        a->snd_cpu.irq_vec = 0x0038u;
    }
    a->reset_asserted = st;
    a->sreset_old = st;
}

void bublbobl_audio_reset(BublboblAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->rom, sizeof(a->rom));
    z80_reset(&a->snd_cpu);
    a->snd_cpu.im = 1u;
    a->snd_cpu.irq_vec = 0x0038u;
    snd_attach(a);

    ym2203_reset(&a->ym2203);
    ym3526_init(&a->ym3526, BUBLBOBL_YM3526_CLOCK_HZ);

    a->main_to_sound = 0u;
    a->sound_to_main = 0u;
    a->main_to_sound_pending = 0u;
    a->sound_to_main_pending = 0u;
    a->sound_nmi_enable = 0u;
    a->sound_nmi_prev = 0u;
    a->sreset_old = 0u;
    a->reset_asserted = 0u;
    a->prev_irq = 0u;

    a->last_main_cycles = 0u;
    a->next_ym3526_cyc = BUBLBOBL_CYC_PER_YM3526;
    a->next_sample_cyc = BUBLBOBL_CYC_PER_SAMPLE;
    a->ym3526_last = 0;
    a->hp_prev_x = 0.0f;
    a->hp_prev_y = 0.0f;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;

    a->snd_nmis = 0u;
    a->snd_irqs = 0u;
    a->ym2203_writes = 0u;
    a->ym3526_writes = 0u;
    a->main_cmds = 0u;
    a->snd_missing = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;
    bublbobl_audio_clear_buffers();
}

static void run_snd_to(BublboblAudio *a, uint64_t target_snd) {
    if (a->reset_asserted) {
        a->snd_cpu.cycles = target_snd;
        return;
    }
    if (!a->snd_cpu.missing_hit && a->snd_cpu.cycles < target_snd) {
        bublbobl_sound_z80_run(&a->snd_cpu, target_snd);
        if (a->snd_cpu.missing_hit) {
            a->snd_missing++;
            fprintf(stderr, "[SND-MISSING] Bubble Bobble sound Z80 PC=0x%04X from 0x%04X\n",
                    (unsigned)a->snd_cpu.missing_key, (unsigned)a->snd_cpu.missing_from_key);
        }
    }
    if (a->snd_cpu.cycles < target_snd) {
        a->snd_cpu.cycles = target_snd;
    }
}

void bublbobl_audio_catchup_ctx(BublboblAudio *a, uint64_t main_cycles) {
    if (!a || main_cycles <= a->last_main_cycles) return;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = BUBLBOBL_CYC_PER_SAMPLE * spd * ratio;
    double eff_out_rate = (double)BUBLBOBL_AUDIO_RATE / ratio;

    while (a->last_main_cycles < main_cycles) {
        double next_ev = (double)main_cycles;
        if (a->next_ym3526_cyc < next_ev) next_ev = a->next_ym3526_cyc;
        if (a->next_sample_cyc < next_ev) next_ev = a->next_sample_cyc;
        uint64_t target = (uint64_t)next_ev;
        if (target <= a->last_main_cycles) target = a->last_main_cycles + 1u;
        if (target > main_cycles) target = main_cycles;

        uint64_t target_snd = (uint64_t)((double)target * BUBLBOBL_SND_RATIO);
        run_snd_to(a, target_snd);
        a->last_main_cycles = target;

        if ((double)target >= a->next_ym3526_cyc) {
            if (!a->reset_asserted) {
                a->ym3526_last = ym3526_step_sample(&a->ym3526);
                update_sound_irq(a);
            } else {
                a->ym3526_last = 0;
            }
            a->next_ym3526_cyc += BUBLBOBL_CYC_PER_YM3526;
        }

        if ((double)target >= a->next_sample_cyc) {
            if (a->reset_asserted) {
                emit_sample(a, 0.0f);
            } else {
                float s_opn = ym2203_render_sample(&a->ym2203, BUBLBOBL_YM2203_CLOCK_HZ, eff_out_rate);
                update_sound_irq(a);
                float s_opl = (float)a->ym3526_last / 32768.0f;
                /* Calibrated YM2203/YM3526 mix matching MAME bublbobl loudness ratio */
                emit_sample(a, s_opn * 1.10f + s_opl * 0.28f);
            }
            a->next_sample_cyc += cyc_per_samp;
        }
    }
}

uint8_t bublbobl_audio_main_read_latch(BublboblAudio *a, uint64_t main_cycles) {
    if (!a) return 0xFFu;
    bublbobl_audio_catchup_ctx(a, main_cycles);
    a->sound_to_main_pending = 0u;
    return a->sound_to_main;
}

void bublbobl_audio_main_write_latch(BublboblAudio *a, uint64_t main_cycles, uint8_t val) {
    if (!a) return;
    bublbobl_audio_catchup_ctx(a, main_cycles);
    a->main_to_sound = val;
    a->main_to_sound_pending = 1u;
    a->main_cmds++;
    update_sound_nmi(a);
}

uint8_t bublbobl_audio_semaphores_r(BublboblAudio *a, uint64_t main_cycles) {
    if (!a) return 0xFCu;
    bublbobl_audio_catchup_ctx(a, main_cycles);
    uint8_t ret = 0xFCu;
    if (a->main_to_sound_pending) ret |= 0x02u;
    if (a->sound_to_main_pending) ret |= 0x01u;
    return ret;
}

void bublbobl_audio_reset_w(BublboblAudio *a, uint64_t main_cycles, int asserted) {
    if (!a) return;
    bublbobl_audio_catchup_ctx(a, main_cycles);
    apply_common_sreset(a, asserted);
}

void bublbobl_audio_save(const BublboblAudio *a, BublboblAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->af = a->snd_cpu.af.w; out->bc = a->snd_cpu.bc.w; out->de = a->snd_cpu.de.w; out->hl = a->snd_cpu.hl.w;
    out->af2 = a->snd_cpu.af2.w; out->bc2 = a->snd_cpu.bc2.w; out->de2 = a->snd_cpu.de2.w; out->hl2 = a->snd_cpu.hl2.w;
    out->ix = a->snd_cpu.ix.w; out->iy = a->snd_cpu.iy.w;
    out->sp = a->snd_cpu.sp; out->pc = a->snd_cpu.pc;
    out->i = a->snd_cpu.i; out->r = a->snd_cpu.r;
    out->iff1 = a->snd_cpu.iff1; out->iff2 = a->snd_cpu.iff2;
    out->im = a->snd_cpu.im; out->halted = a->snd_cpu.halted;
    out->nmi_pending = a->snd_cpu.nmi_pending;
    out->irq_pending = a->snd_cpu.irq_pending;
    out->ei_delay = a->snd_cpu.ei_delay;
    out->snd_cycles = a->snd_cpu.cycles;
    memcpy(out->ram, &a->snd_cpu.mem[0x8000], sizeof(out->ram));

    out->ym2203 = a->ym2203;
    out->ym3526 = a->ym3526;
    out->main_to_sound = a->main_to_sound;
    out->sound_to_main = a->sound_to_main;
    out->main_to_sound_pending = a->main_to_sound_pending;
    out->sound_to_main_pending = a->sound_to_main_pending;
    out->sound_nmi_enable = a->sound_nmi_enable;
    out->sound_nmi_prev = a->sound_nmi_prev;
    out->sreset_old = a->sreset_old;
    out->reset_asserted = a->reset_asserted;
    out->prev_irq = a->prev_irq;
    out->last_main_cycles = a->last_main_cycles;
    out->next_ym3526_cyc = a->next_ym3526_cyc;
    out->next_sample_cyc = a->next_sample_cyc;
    out->ym3526_last = a->ym3526_last;
    out->hp_prev_x = a->hp_prev_x;
    out->hp_prev_y = a->hp_prev_y;
}

void bublbobl_audio_restore(BublboblAudio *a, const BublboblAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->rom, sizeof(a->rom));
    memcpy(&a->snd_cpu.mem[0x8000], in->ram, sizeof(in->ram));
    a->snd_cpu.af.w = in->af; a->snd_cpu.bc.w = in->bc; a->snd_cpu.de.w = in->de; a->snd_cpu.hl.w = in->hl;
    a->snd_cpu.af2.w = in->af2; a->snd_cpu.bc2.w = in->bc2; a->snd_cpu.de2.w = in->de2; a->snd_cpu.hl2.w = in->hl2;
    a->snd_cpu.ix.w = in->ix; a->snd_cpu.iy.w = in->iy;
    a->snd_cpu.sp = in->sp; a->snd_cpu.pc = in->pc;
    a->snd_cpu.i = in->i; a->snd_cpu.r = in->r;
    a->snd_cpu.iff1 = in->iff1; a->snd_cpu.iff2 = in->iff2;
    a->snd_cpu.im = in->im; a->snd_cpu.halted = in->halted;
    a->snd_cpu.nmi_pending = in->nmi_pending;
    a->snd_cpu.irq_pending = in->irq_pending;
    a->snd_cpu.ei_delay = in->ei_delay;
    a->snd_cpu.irq_vec = 0x0038u;
    a->snd_cpu.cycles = in->snd_cycles;
    snd_attach(a);

    a->ym2203 = in->ym2203;
    a->ym3526 = in->ym3526;
    a->main_to_sound = in->main_to_sound;
    a->sound_to_main = in->sound_to_main;
    a->main_to_sound_pending = in->main_to_sound_pending;
    a->sound_to_main_pending = in->sound_to_main_pending;
    a->sound_nmi_enable = in->sound_nmi_enable;
    a->sound_nmi_prev = in->sound_nmi_prev;
    a->sreset_old = in->sreset_old;
    a->reset_asserted = in->reset_asserted;
    a->prev_irq = in->prev_irq;
    a->last_main_cycles = in->last_main_cycles;
    a->next_ym3526_cyc = in->next_ym3526_cyc;
    a->next_sample_cyc = in->next_sample_cyc;
    a->ym3526_last = in->ym3526_last;
    a->hp_prev_x = in->hp_prev_x;
    a->hp_prev_y = in->hp_prev_y;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    bublbobl_audio_clear_buffers();
}

#ifdef _WIN32
static void clear_waveout(BublboblAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < BUBLBOBL_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

int bublbobl_audio_open(void) {
    BublboblAudio *a = g_audio;
    if (!a || a->waveout_open) return a ? 1 : 0;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = BUBLBOBL_AUDIO_RATE;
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
    for (int i = 0; i < BUBLBOBL_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(BUBLBOBL_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void bublbobl_audio_close(void) {
    BublboblAudio *a = g_audio;
    if (!a || !a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < BUBLBOBL_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void bublbobl_audio_clear_buffers(void) {
    if (g_audio) clear_waveout(g_audio);
}

void bublbobl_audio_submit(void) {
    BublboblAudio *a = g_audio;
    if (!a || !a->waveout_open || a->muted || a->pcm_count <= 0) {
        if (a) a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < BUBLBOBL_WAVEOUT_BUFS; i++) {
        if ((a->whdr[i].dwFlags & WHDR_DONE) == 0) queued++;
    }
    if (queued == 0) {
        const int pre_samples = 800;
        for (int p = 0; p < 2; p++) {
            WAVEHDR *hdr = &a->whdr[a->wpos];
            if ((hdr->dwFlags & WHDR_DONE) == 0) break;
            memset(a->wbuf[a->wpos], 0, (size_t)pre_samples * 2 * sizeof(int16_t));
            hdr->dwBufferLength = (DWORD)((size_t)pre_samples * 2 * sizeof(int16_t));
            hdr->dwFlags &= ~WHDR_DONE;
            waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
            a->wpos = (a->wpos + 1) % BUBLBOBL_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > BUBLBOBL_WAVEOUT_SAMPLES) ? BUBLBOBL_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % BUBLBOBL_WAVEOUT_BUFS;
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
int  bublbobl_audio_open(void)          { return 0; }
void bublbobl_audio_close(void)         {}
void bublbobl_audio_clear_buffers(void) { if (g_audio) g_audio->pcm_count = 0; }
void bublbobl_audio_submit(void)        { if (g_audio) g_audio->pcm_count = 0; }
#endif

void bublbobl_audio_set_muted(int muted) {
    if (g_audio) g_audio->muted = muted ? 1 : 0;
}

int bublbobl_audio_is_muted(void) {
    return g_audio ? g_audio->muted : 1;
}

void bublbobl_audio_catchup(uint64_t main_cycles) {
    if (g_audio) bublbobl_audio_catchup_ctx(g_audio, main_cycles);
}

void bublbobl_audio_set_speed(double r) {
    if (!g_audio) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio->speed_ratio = r;
}

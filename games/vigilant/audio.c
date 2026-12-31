#include "audio.h"
#include "z80_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Vigilante (Irem M75) audio clocks from MAME vigilant.cpp:1221-1255:
 *   Main Z80   = 3,579,545 Hz
 *   Sound Z80  = 3,579,545 Hz (1:1 with main Z80)
 *   YM2151 OPM = 3,579,545 Hz (stereo)
 *   Sound NMI  = 18,432,000 / 3 / 384 / 2 = 8,000.0 Hz (447.443125 cyc/NMI)
 */
#define VIGILANT_SND_CLOCK_HZ   3579545.0
#define VIGILANT_NMI_HZ         (18432000.0 / 3.0 / 384.0 / 2.0)
#define VIGILANT_CYC_PER_NMI    (VIGILANT_SND_CLOCK_HZ / VIGILANT_NMI_HZ)
#define VIGILANT_SND_PER_SAMPLE (VIGILANT_SND_CLOCK_HZ / (double)VIGILANT_AUDIO_RATE)

#define VIGILANT_YM_GAIN        0.65f
#define VIGILANT_DAC_GAIN       0.42f
#define VIGILANT_HP_R           0.998f

static VigilantAudio *g_audio = NULL;

void vigilant_audio_bind(VigilantAudio *a) {
    g_audio = a;
}

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open audio ROM: %s\n", path);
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
    float s = x * 32768.0f;
    if (s > 32767.0f)  s = 32767.0f;
    if (s < -32768.0f) s = -32768.0f;
    return (int16_t)s;
}

static void emit_sample(VigilantAudio *a, float in_l, float in_r) {
    float yl = in_l - a->hp_prev_x_l + VIGILANT_HP_R * a->hp_prev_y_l;
    a->hp_prev_x_l = in_l;
    a->hp_prev_y_l = yl;

    float yr = in_r - a->hp_prev_x_r + VIGILANT_HP_R * a->hp_prev_y_r;
    a->hp_prev_x_r = in_r;
    a->hp_prev_y_r = yr;

    int16_t sl = clamp_pcm(yl);
    int16_t sr = clamp_pcm(yr);

    int16_t ml = (sl < 0) ? (int16_t)(-(int)sl) : sl;
    int16_t mr = (sr < 0) ? (int16_t)(-(int)sr) : sr;
    int16_t mag = (ml > mr) ? ml : mr;
    if (mag > a->peak_sample) a->peak_sample = mag;
    a->samples_generated++;

    if (!a->muted && a->pcm_count < VIGILANT_AUDIO_MAX_BUF) {
        a->pcm_buf[a->pcm_count * 2 + 0] = sl;
        a->pcm_buf[a->pcm_count * 2 + 1] = sr;
        a->pcm_count++;
    }
}

static void update_snd_irq(VigilantAudio *a) {
    /* RST_NEG_BUFFER (MAME rstbuf.cpp + vigilant.cpp:1239-1246):
     *   soundlatch -> RST 0x18 (0xDF)
     *   YM2151 IRQ -> RST 0x28 (0xEF)
     *   Both       -> RST 0x08 (0xDF & 0xEF = 0xCF)
     */
    uint8_t l = a->latch_irq ? 1u : 0u;
    uint8_t y = ym2151_irq_active(&a->ym) ? 1u : 0u;
    if (l && y) {
        a->snd_cpu.irq_vec = 0x0008u;
        a->snd_cpu.irq_pending = 1u;
    } else if (l) {
        a->snd_cpu.irq_vec = 0x0018u;
        a->snd_cpu.irq_pending = 1u;
    } else if (y) {
        a->snd_cpu.irq_vec = 0x0028u;
        a->snd_cpu.irq_pending = 1u;
    } else {
        a->snd_cpu.irq_pending = 0u;
    }
}

static void catchup_chips(VigilantAudio *a, uint64_t target_snd_cyc) {
    if (target_snd_cyc <= a->last_chip_cyc) return;
    uint64_t dsnd = target_snd_cyc - a->last_chip_cyc;
    a->last_chip_cyc = target_snd_cyc;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double snd_per_samp = VIGILANT_SND_PER_SAMPLE * spd * ratio;
    double eff_out_rate = (double)VIGILANT_AUDIO_RATE / (spd * ratio);

    a->sample_accum += (double)dsnd;
    while (a->sample_accum >= snd_per_samp) {
        a->sample_accum -= snd_per_samp;
        float yl = 0.0f, yr = 0.0f;
        ym2151_render_stereo(&a->ym, VIGILANT_SND_CLOCK_HZ, eff_out_rate, &yl, &yr);
        float d = a->dac_sample * VIGILANT_DAC_GAIN;
        emit_sample(a, yl * VIGILANT_YM_GAIN + d, yr * VIGILANT_YM_GAIN + d);
    }
    update_snd_irq(a);
}

static uint8_t snd_port_read(Z80CPU *c, uint16_t port) {
    VigilantAudio *a = (VigilantAudio *)c->user;
    switch (port & 0xFFu) {
        case 0x00u:
        case 0x01u:
            catchup_chips(a, c->cycles);
            return ym2151_read(&a->ym, (uint8_t)(port & 1u));
        case 0x80u:
        case 0x81u:
            a->latch_rd++;
            return a->sound_latch;
        case 0x84u:
            return a->sample_rom[a->sample_addr];
        default:
            return 0xFFu;
    }
}

static void snd_port_write(Z80CPU *c, uint16_t port, uint8_t val) {
    VigilantAudio *a = (VigilantAudio *)c->user;
    switch (port & 0xFFu) {
        case 0x00u:
        case 0x01u:
            catchup_chips(a, c->cycles);
            ym2151_write(&a->ym, (uint8_t)(port & 1u), val);
            update_snd_irq(a);
            break;
        case 0x80u:
            a->sample_addr = (uint16_t)((a->sample_addr & 0xFF00u) | (uint16_t)val);
            break;
        case 0x81u:
            a->sample_addr = (uint16_t)((a->sample_addr & 0x00FFu) | ((uint16_t)val << 8));
            break;
        case 0x82u:
            catchup_chips(a, c->cycles);
            a->dac_sample = ((float)val - 128.0f) / 128.0f;
            a->sample_addr = (uint16_t)(a->sample_addr + 1u);
            a->dac_wr++;
            break;
        case 0x83u:
            a->latch_irq = 0u;
            a->latch_ack++;
            update_snd_irq(a);
            break;
        default:
            break;
    }
}

static void snd_attach(VigilantAudio *a) {
    a->snd_cpu.user         = a;
    a->snd_cpu.hw_read      = NULL;
    a->snd_cpu.hw_write     = NULL;
    a->snd_cpu.port_read    = snd_port_read;
    a->snd_cpu.port_write   = snd_port_write;
    a->snd_cpu.ram_exec     = NULL;
    a->snd_cpu.missing_path = "faltantes_vigilant_snd.txt";

    memset(a->snd_cpu.page_flags, Z80_PAGE_HW, sizeof(a->snd_cpu.page_flags));
    z80_set_pages(&a->snd_cpu, 0x0000u, 0xEFFFu, Z80_PAGE_ROM);
    z80_set_pages(&a->snd_cpu, 0xF000u, 0xFFFFu, Z80_PAGE_RAM);
}

int vigilant_audio_load_roms(VigilantAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));

    uint8_t snd_full[0x10000];
    if (!load_exact(rom_dir, "g05_c02.bin", snd_full, sizeof(snd_full))) return 0;
    memcpy(a->snd_rom, snd_full, sizeof(a->snd_rom));

    if (!load_exact(rom_dir, "d04_c01.bin", a->sample_rom, sizeof(a->sample_rom))) return 0;

    ym2151_init_tables();
    a->speed_ratio = 1.0;
    a->drc_ratio = 1.0;
    vigilant_audio_reset(a);
    return 1;
}

void vigilant_audio_reset(VigilantAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->snd_rom, sizeof(a->snd_rom));
    z80_reset(&a->snd_cpu);
    a->snd_cpu.im = 0u;
    a->snd_cpu.irq_vec = 0x0018u;
    snd_attach(a);

    ym2151_reset(&a->ym);

    a->sample_addr = 0u;
    a->dac_sample = 0.0f;
    a->sound_latch = 0u;
    a->latch_irq = 0u;

    a->last_main_cycles = 0u;
    a->last_chip_cyc = 0u;
    a->sample_accum = 0.0;
    a->next_nmi_cyc = VIGILANT_CYC_PER_NMI;
    a->drc_ratio = 1.0;
    a->hp_prev_x_l = 0.0f; a->hp_prev_y_l = 0.0f;
    a->hp_prev_x_r = 0.0f; a->hp_prev_y_r = 0.0f;
    a->pcm_count = 0;

    a->snd_irqs = 0u;
    a->snd_nmis = 0u;
    a->snd_missing = 0u;
    a->latch_rd = 0u;
    a->latch_ack = 0u;
    a->dac_wr = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;

    vigilant_audio_clear_buffers();
}

static void run_snd_to(VigilantAudio *a, uint64_t target_cyc) {
    const uint64_t step = 80u; /* ~1 sample at 48 kHz for accurate YM2151 timers & DAC */
    while (a->snd_cpu.cycles < target_cyc && !a->snd_cpu.missing_hit && !a->snd_cpu.stop) {
        if ((double)a->snd_cpu.cycles >= a->next_nmi_cyc) {
            a->snd_cpu.nmi_pending = 1u;
            a->next_nmi_cyc += VIGILANT_CYC_PER_NMI;
            a->snd_nmis++;
        }

        uint64_t next = a->snd_cpu.cycles + step;
        if ((double)next > a->next_nmi_cyc) {
            uint64_t nmi_i = (uint64_t)a->next_nmi_cyc;
            if (nmi_i > a->snd_cpu.cycles) {
                next = nmi_i;
            }
        }
        if (next > target_cyc) next = target_cyc;

        update_snd_irq(a);
        if (a->snd_cpu.irq_pending && a->snd_cpu.iff1 && !a->snd_cpu.ei_delay) {
            a->snd_irqs++;
        }

        vigilant_sound_z80_run(&a->snd_cpu, next);
        catchup_chips(a, a->snd_cpu.cycles);

        if (a->snd_cpu.missing_hit) {
            a->snd_missing++;
            fprintf(stderr, "[SND-MISSING] Vigilante sound Z80 PC=0x%04X from 0x%04X\n",
                    (unsigned)a->snd_cpu.missing_key, (unsigned)a->snd_cpu.missing_from_key);
            break;
        }
    }
}

void vigilant_audio_cmd_w(VigilantAudio *a, uint64_t main_cycles, uint8_t val) {
    vigilant_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
    a->latch_irq = 1u;
    update_snd_irq(a);
}

void vigilant_audio_catchup_ctx(VigilantAudio *a, uint64_t main_cycles) {
    if (main_cycles <= a->last_main_cycles) return;
    a->last_main_cycles = main_cycles;
    run_snd_to(a, main_cycles);
}

void vigilant_audio_save(const VigilantAudio *a, VigilantAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->af = a->snd_cpu.af; out->bc = a->snd_cpu.bc; out->de = a->snd_cpu.de; out->hl = a->snd_cpu.hl;
    out->af2 = a->snd_cpu.af2; out->bc2 = a->snd_cpu.bc2; out->de2 = a->snd_cpu.de2; out->hl2 = a->snd_cpu.hl2;
    out->ix = a->snd_cpu.ix; out->iy = a->snd_cpu.iy;
    out->sp = a->snd_cpu.sp; out->pc = a->snd_cpu.pc;
    out->i = a->snd_cpu.i; out->r = a->snd_cpu.r;
    out->iff1 = a->snd_cpu.iff1; out->iff2 = a->snd_cpu.iff2;
    out->im = a->snd_cpu.im; out->halted = a->snd_cpu.halted;
    out->nmi_pending = a->snd_cpu.nmi_pending;
    out->irq_pending = a->snd_cpu.irq_pending;
    out->ei_delay = a->snd_cpu.ei_delay;
    out->irq_vec = a->snd_cpu.irq_vec;
    out->snd_cycles = a->snd_cpu.cycles;
    memcpy(out->ram, &a->snd_cpu.mem[0xF000], sizeof(out->ram));

    out->ym = a->ym;
    out->sample_addr = a->sample_addr;
    out->dac_sample = a->dac_sample;
    out->sound_latch = a->sound_latch;
    out->latch_irq = a->latch_irq;
    out->last_main_cycles = a->last_main_cycles;
    out->last_chip_cyc = a->last_chip_cyc;
    out->sample_accum = a->sample_accum;
    out->next_nmi_cyc = a->next_nmi_cyc;
    out->hp_prev_x_l = a->hp_prev_x_l; out->hp_prev_y_l = a->hp_prev_y_l;
    out->hp_prev_x_r = a->hp_prev_x_r; out->hp_prev_y_r = a->hp_prev_y_r;
}

void vigilant_audio_restore(VigilantAudio *a, const VigilantAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->snd_rom, sizeof(a->snd_rom));
    memcpy(&a->snd_cpu.mem[0xF000], in->ram, sizeof(in->ram));
    a->snd_cpu.af = in->af; a->snd_cpu.bc = in->bc; a->snd_cpu.de = in->de; a->snd_cpu.hl = in->hl;
    a->snd_cpu.af2 = in->af2; a->snd_cpu.bc2 = in->bc2; a->snd_cpu.de2 = in->de2; a->snd_cpu.hl2 = in->hl2;
    a->snd_cpu.ix = in->ix; a->snd_cpu.iy = in->iy;
    a->snd_cpu.sp = in->sp; a->snd_cpu.pc = in->pc;
    a->snd_cpu.i = in->i; a->snd_cpu.r = in->r;
    a->snd_cpu.iff1 = in->iff1; a->snd_cpu.iff2 = in->iff2;
    a->snd_cpu.im = in->im; a->snd_cpu.halted = in->halted;
    a->snd_cpu.nmi_pending = in->nmi_pending;
    a->snd_cpu.irq_pending = in->irq_pending;
    a->snd_cpu.ei_delay = in->ei_delay;
    a->snd_cpu.irq_vec = in->irq_vec;
    a->snd_cpu.cycles = in->snd_cycles;
    snd_attach(a);

    a->ym = in->ym;
    a->sample_addr = in->sample_addr;
    a->dac_sample = in->dac_sample;
    a->sound_latch = in->sound_latch;
    a->latch_irq = in->latch_irq;
    a->last_main_cycles = in->last_main_cycles;
    a->last_chip_cyc = in->last_chip_cyc;
    a->sample_accum = in->sample_accum;
    a->next_nmi_cyc = in->next_nmi_cyc;
    a->hp_prev_x_l = in->hp_prev_x_l; a->hp_prev_y_l = in->hp_prev_y_l;
    a->hp_prev_x_r = in->hp_prev_x_r; a->hp_prev_y_r = in->hp_prev_y_r;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;

    vigilant_audio_clear_buffers();
}

#ifdef _WIN32
static void clear_waveout(VigilantAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < VIGILANT_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

int vigilant_audio_open(void) {
    VigilantAudio *a = g_audio;
    if (!a || a->waveout_open) return a ? 1 : 0;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = VIGILANT_AUDIO_RATE;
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
    for (int i = 0; i < VIGILANT_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(VIGILANT_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void vigilant_audio_close(void) {
    VigilantAudio *a = g_audio;
    if (!a || !a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < VIGILANT_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void vigilant_audio_clear_buffers(void) {
    if (g_audio) clear_waveout(g_audio);
}

void vigilant_audio_submit(void) {
    VigilantAudio *a = g_audio;
    if (!a || !a->waveout_open || a->muted || a->pcm_count <= 0) {
        if (a) a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < VIGILANT_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % VIGILANT_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > VIGILANT_WAVEOUT_SAMPLES) ? VIGILANT_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % VIGILANT_WAVEOUT_BUFS;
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
int  vigilant_audio_open(void)          { return 0; }
void vigilant_audio_close(void)         {}
void vigilant_audio_clear_buffers(void) { if (g_audio) g_audio->pcm_count = 0; }
void vigilant_audio_submit(void)        { if (g_audio) g_audio->pcm_count = 0; }
#endif

void vigilant_audio_set_muted(int muted) {
    if (g_audio) g_audio->muted = muted ? 1 : 0;
}

int vigilant_audio_is_muted(void) {
    return g_audio ? g_audio->muted : 1;
}

void vigilant_audio_catchup(uint64_t main_cycles) {
    if (g_audio) vigilant_audio_catchup_ctx(g_audio, main_cycles);
}

void vigilant_audio_set_speed(double r) {
    if (!g_audio) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio->speed_ratio = r;
}

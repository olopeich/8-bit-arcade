#include "audio.h"
#include "z80_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Crime Fighters (GX821) audio clocks from MAME crimfght.cpp:
 *   Main Konami 052001 = 24.000 MHz / 8 = 3.000000 MHz (effective)
 *   Sound Z80          = 3.579545 MHz
 *   YM2151 OPM         = 3.579545 MHz (stereo 1.0/1.0)
 *   K007232 PCM        = 3.579545 MHz (0.20 each to L/R)
 */
#define CRIMFGHT_MAIN_CLOCK_HZ  3000000.0
#define CRIMFGHT_SND_CLOCK_HZ   3579545.0
#define CRIMFGHT_SND_PER_SAMPLE (CRIMFGHT_SND_CLOCK_HZ / (double)CRIMFGHT_AUDIO_RATE)

static CrimfghtAudio *g_audio = NULL;

void crimfght_audio_bind(CrimfghtAudio *a) {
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
    float scaled = x * 32768.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    return (int16_t)scaled;
}

static void emit_sample(CrimfghtAudio *a, float in_l, float in_r) {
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
    if (mag > a->peak_sample) a->peak_sample = mag;
    a->samples_generated++;

    if (a->enabled && !a->muted && a->pcm_count < CRIMFGHT_AUDIO_MAX_BUF) {
        a->pcm_buf[a->pcm_count * 2 + 0] = sl;
        a->pcm_buf[a->pcm_count * 2 + 1] = sr;
        a->pcm_count++;
    }
}

static void catchup_chips(CrimfghtAudio *a, uint64_t target_snd_cyc) {
    if (target_snd_cyc <= a->last_audio_snd_cyc) return;
    uint64_t dsnd = target_snd_cyc - a->last_audio_snd_cyc;
    a->last_audio_snd_cyc = target_snd_cyc;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double snd_per_samp = CRIMFGHT_SND_PER_SAMPLE * spd * ratio;
    double eff_out_rate = (double)CRIMFGHT_AUDIO_RATE / (spd * ratio);

    a->sample_accum += (double)dsnd;
    while (a->sample_accum >= snd_per_samp) {
        a->sample_accum -= snd_per_samp;
        float yl = 0.0f, yr = 0.0f;
        float pl = 0.0f, pr = 0.0f;
        ym2151_render_stereo(&a->ym, CRIMFGHT_SND_CLOCK_HZ, eff_out_rate, &yl, &yr);
        k007232_render_stereo(&a->pcm, a->pcm_rom, sizeof(a->pcm_rom),
                              CRIMFGHT_SND_CLOCK_HZ, eff_out_rate, &pl, &pr);
        emit_sample(a, yl + pl, yr + pr);
    }
}

static uint8_t snd_hw_read(Z80CPU *c, uint16_t addr) {
    CrimfghtAudio *a = (CrimfghtAudio *)c->user;
    if (addr >= 0x8000u && addr < 0xA000u) {
        return c->mem[0x8000u | (addr & 0x07FFu)];
    }
    if (addr >= 0xA000u && addr < 0xC000u) {
        catchup_chips(a, c->cycles);
        return ym2151_read(&a->ym, (uint8_t)(addr & 1u));
    }
    if (addr >= 0xC000u && addr < 0xE000u) {
        a->latch_reads++;
        return a->sound_latch;
    }
    if (addr >= 0xE000u) {
        catchup_chips(a, c->cycles);
        return k007232_read(&a->pcm, (uint8_t)(addr & 0x0Fu), a->pcm_rom, sizeof(a->pcm_rom));
    }
    return 0xFFu;
}

static void snd_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    CrimfghtAudio *a = (CrimfghtAudio *)c->user;
    if (addr >= 0x8000u && addr < 0xA000u) {
        c->mem[0x8000u | (addr & 0x07FFu)] = val;
        return;
    }
    if (addr >= 0xA000u && addr < 0xC000u) {
        catchup_chips(a, c->cycles);
        uint8_t off = (uint8_t)(addr & 1u);
        if (off == 1u && a->ym.addr == 0x1Bu) {
            /* YM2151 CT2 (bit 7) -> bank_a, CT1 (bit 6) -> bank_b */
            k007232_set_bank(&a->pcm, (val >> 7) & 1, (val >> 6) & 1);
        }
        ym2151_write(&a->ym, off, val);
        return;
    }
    if (addr >= 0xE000u) {
        catchup_chips(a, c->cycles);
        k007232_write(&a->pcm, (uint8_t)(addr & 0x0Fu), val, a->pcm_rom, sizeof(a->pcm_rom));
        return;
    }
}

static void snd_attach(CrimfghtAudio *a) {
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.user         = a;
    a->snd_cpu.missing_path = "faltantes_crimfght_sound.txt";
    z80_set_pages(&a->snd_cpu, 0x0000u, 0x7FFFu, Z80_PAGE_ROM);
    z80_set_pages(&a->snd_cpu, 0x8000u, 0x87FFu, Z80_PAGE_RAM);
    z80_set_pages(&a->snd_cpu, 0x8800u, 0xFFFFu, Z80_PAGE_HW);
}

int crimfght_audio_load_roms(CrimfghtAudio *a, const char *rom_dir) {
    if (!load_exact(rom_dir, "821l01.h4", a->rom, sizeof(a->rom))) return 0;
    if (!load_exact(rom_dir, "821k03.e5", a->pcm_rom, sizeof(a->pcm_rom))) return 0;
    ym2151_init_tables();
    return 1;
}

void crimfght_audio_reset(CrimfghtAudio *a) {
    ym2151_reset(&a->ym);
    k007232_reset(&a->pcm);
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    z80_reset(&a->snd_cpu);
    memcpy(&a->snd_cpu.mem[0x0000], a->rom, sizeof(a->rom));
    a->snd_cpu.irq_vec = 0x0038u;
    snd_attach(a);

    a->sound_latch        = 0u;
    a->last_main_cycles   = 0u;
    a->last_audio_snd_cyc = 0u;
    a->sample_accum       = 0.0;
    a->hp_prev_x_l = a->hp_prev_y_l = 0.0f;
    a->hp_prev_x_r = a->hp_prev_y_r = 0.0f;
    a->pcm_count          = 0;
    a->drc_ratio          = 1.0;
    a->snd_irqs           = 0u;
    a->latch_reads        = 0u;
    a->snd_missing        = 0u;
    a->samples_generated  = 0u;
    a->peak_sample        = 0;
    if (a->speed_ratio <= 0.1) a->speed_ratio = 1.0;
}

void crimfght_audio_catchup_ctx(CrimfghtAudio *a, uint64_t main_cycles) {
    if (!a || main_cycles <= a->last_main_cycles) return;
    uint64_t target_snd = (uint64_t)((double)main_cycles * (CRIMFGHT_SND_CLOCK_HZ / CRIMFGHT_MAIN_CLOCK_HZ));
    a->last_main_cycles = main_cycles;

    if (target_snd > a->snd_cpu.cycles) {
        a->snd_cpu.stop = 0;
        a->snd_cpu.missing_hit = 0;
        crimfght_sound_z80_run(&a->snd_cpu, target_snd);
        if (a->snd_cpu.missing_hit) {
            a->snd_missing++;
            a->snd_cpu.missing_hit = 0;
            a->snd_cpu.stop = 0;
            /* Recover cleanly so audio never stalls if a rare handler is missing */
            a->snd_cpu.cycles = target_snd;
        }
    }
    catchup_chips(a, target_snd);
}

void crimfght_audio_command_w(CrimfghtAudio *a, uint64_t main_cycles, uint8_t val) {
    if (!a) return;
    crimfght_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
    /* Match audiocpu_irq_ack flip-flop U86: latch write asserts IRQ0, cleared on ack */
    a->snd_cpu.irq_pending = 1u;
    a->snd_cpu.irq_vec     = 0x0038u;
    a->snd_cpu.halted      = 0u;
    a->snd_irqs++;
}

void crimfght_audio_save(const CrimfghtAudio *a, CrimfghtAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->af = a->snd_cpu.af; out->bc = a->snd_cpu.bc; out->de = a->snd_cpu.de; out->hl = a->snd_cpu.hl;
    out->af2 = a->snd_cpu.af2; out->bc2 = a->snd_cpu.bc2; out->de2 = a->snd_cpu.de2; out->hl2 = a->snd_cpu.hl2;
    out->ix = a->snd_cpu.ix; out->iy = a->snd_cpu.iy;
    out->sp = a->snd_cpu.sp; out->pc = a->snd_cpu.pc;
    out->i = a->snd_cpu.i; out->r = a->snd_cpu.r;
    out->iff1 = a->snd_cpu.iff1; out->iff2 = a->snd_cpu.iff2; out->im = a->snd_cpu.im;
    out->halted = a->snd_cpu.halted;
    out->nmi_pending = a->snd_cpu.nmi_pending;
    out->irq_pending = a->snd_cpu.irq_pending;
    out->ei_delay = a->snd_cpu.ei_delay;
    out->irq_vec = a->snd_cpu.irq_vec;
    out->snd_cycles = a->snd_cpu.cycles;
    memcpy(out->ram, &a->snd_cpu.mem[0x8000], sizeof(out->ram));
    out->ym = a->ym;
    out->pcm = a->pcm;
    out->sound_latch = a->sound_latch;
    out->last_main_cycles = a->last_main_cycles;
    out->last_audio_snd_cyc = a->last_audio_snd_cyc;
    out->sample_accum = a->sample_accum;
    out->hp_prev_x_l = a->hp_prev_x_l; out->hp_prev_y_l = a->hp_prev_y_l;
    out->hp_prev_x_r = a->hp_prev_x_r; out->hp_prev_y_r = a->hp_prev_y_r;
}

void crimfght_audio_restore(CrimfghtAudio *a, const CrimfghtAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(&a->snd_cpu.mem[0x0000], a->rom, sizeof(a->rom));
    memcpy(&a->snd_cpu.mem[0x8000], in->ram, sizeof(in->ram));
    a->snd_cpu.af = in->af; a->snd_cpu.bc = in->bc; a->snd_cpu.de = in->de; a->snd_cpu.hl = in->hl;
    a->snd_cpu.af2 = in->af2; a->snd_cpu.bc2 = in->bc2; a->snd_cpu.de2 = in->de2; a->snd_cpu.hl2 = in->hl2;
    a->snd_cpu.ix = in->ix; a->snd_cpu.iy = in->iy;
    a->snd_cpu.sp = in->sp; a->snd_cpu.pc = in->pc;
    a->snd_cpu.i = in->i; a->snd_cpu.r = in->r;
    a->snd_cpu.iff1 = in->iff1; a->snd_cpu.iff2 = in->iff2; a->snd_cpu.im = in->im;
    a->snd_cpu.halted = in->halted;
    a->snd_cpu.nmi_pending = in->nmi_pending;
    a->snd_cpu.irq_pending = in->irq_pending;
    a->snd_cpu.ei_delay = in->ei_delay;
    a->snd_cpu.irq_vec = in->irq_vec;
    a->snd_cpu.cycles = in->snd_cycles;
    snd_attach(a);

    a->ym = in->ym;
    a->pcm = in->pcm;
    a->sound_latch = in->sound_latch;
    a->last_main_cycles = in->last_main_cycles;
    a->last_audio_snd_cyc = in->last_audio_snd_cyc;
    a->sample_accum = in->sample_accum;
    a->hp_prev_x_l = in->hp_prev_x_l; a->hp_prev_y_l = in->hp_prev_y_l;
    a->hp_prev_x_r = in->hp_prev_x_r; a->hp_prev_y_r = in->hp_prev_y_r;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    crimfght_audio_clear_buffers();
}

#ifdef _WIN32
int crimfght_audio_open(void) {
    CrimfghtAudio *a = g_audio;
    if (!a) return 0;
    if (a->waveout_open) return 1;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = CRIMFGHT_AUDIO_RATE;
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
    for (int i = 0; i < CRIMFGHT_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(CRIMFGHT_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void crimfght_audio_close(void) {
    CrimfghtAudio *a = g_audio;
    if (!a || !a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < CRIMFGHT_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void crimfght_audio_clear_buffers(void) {
    CrimfghtAudio *a = g_audio;
    if (!a) return;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < CRIMFGHT_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void crimfght_audio_submit(void) {
    CrimfghtAudio *a = g_audio;
    if (!a) return;
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < CRIMFGHT_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % CRIMFGHT_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > CRIMFGHT_WAVEOUT_SAMPLES) ? CRIMFGHT_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % CRIMFGHT_WAVEOUT_BUFS;
        offset += chunk;
        remain -= chunk;
        queued++;
    }
    int err = queued - 3;
    if (err < -3) err = -3;
    if (err > 3)  err = 3;
    a->drc_ratio = 1.0 + 0.002 * (double)err;
    a->pcm_count = 0;
}
#else
int  crimfght_audio_open(void)          { return 0; }
void crimfght_audio_close(void)         {}
void crimfght_audio_clear_buffers(void) { if (g_audio) g_audio->pcm_count = 0; }
void crimfght_audio_submit(void)        { if (g_audio) g_audio->pcm_count = 0; }
#endif

void crimfght_audio_set_muted(int muted) { if (g_audio) g_audio->muted = muted ? 1 : 0; }
int  crimfght_audio_is_muted(void)       { return g_audio ? g_audio->muted : 0; }
void crimfght_audio_catchup(uint64_t mc) { crimfght_audio_catchup_ctx(g_audio, mc); }
void crimfght_audio_set_speed(double r)  { if (g_audio && r > 0.1) g_audio->speed_ratio = r; }

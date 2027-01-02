#include "audio.h"
#include "z80_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Konami (frogger) audio clocks from MAME galaxian.cpp:
 *   Main Z80   = 18,432,000 / 6 = 3,072,000 Hz
 *   Sound Z80  = 14,318,181 / 8 = 1,789,772.5 Hz
 *   AY-3-8910A = 1,789,772.5 Hz
 */
#define FROGGER_MAIN_CLOCK_HZ  3072000.0
#define FROGGER_SND_CLOCK_HZ   (14318181.0 / 8.0)
#define FROGGER_AY_CLOCK_HZ    1789773u
#define FROGGER_CYC_PER_SAMPLE (FROGGER_SND_CLOCK_HZ / (double)FROGGER_AUDIO_RATE)

#define FROGGER_OUT_GAIN       5.20f
#define FROGGER_HP_R           0.998f

static FroggerAudio *g_audio = NULL;

void frogger_audio_bind(FroggerAudio *a) {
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

static void emit_sample(FroggerAudio *a, float raw) {
    float y = raw - a->hp_prev_x + FROGGER_HP_R * a->hp_prev_y;
    a->hp_prev_x = raw;
    a->hp_prev_y = y;

    float scaled = y * FROGGER_OUT_GAIN * 32768.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) a->peak_sample = mag;
    a->samples_generated++;

    if (!a->muted && a->pcm_count < FROGGER_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

static void catchup_ay(FroggerAudio *a, uint64_t target_snd_cyc) {
    if (target_snd_cyc <= a->last_ay_snd_cyc) return;
    uint64_t ds = target_snd_cyc - a->last_ay_snd_cyc;
    a->last_ay_snd_cyc = target_snd_cyc;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = FROGGER_CYC_PER_SAMPLE * spd * ratio;
    double eff_rate = (double)FROGGER_AUDIO_RATE / (spd * ratio);

    a->sample_accum += (double)ds;
    while (a->sample_accum >= cyc_per_samp) {
        a->sample_accum -= cyc_per_samp;
        float s0 = ay8910_sample(&a->ay, eff_rate);
        float mix = a->sys_mute ? 0.0f : s0;
        emit_sample(a, mix);
    }
}

static uint8_t ay_port_a_r(void *user) {
    FroggerAudio *a = (FroggerAudio *)user;
    a->latch_reads++;
    return a->sound_latch;
}

static uint8_t ay_port_b_r(void *user) {
    /* Exact frogger_sound_timer_r (MAME galaxian.cpp):
     *   konami_sound_timer_r with bits 3 and 5 swapped.
     */
    const FroggerAudio *a = (const FroggerAudio *)user;
    uint32_t cyc = (uint32_t)((a->snd_cpu.cycles * 8u) % 40960u);
    uint8_t hibit = 0u;
    if (cyc >= 20480u) {
        hibit = 1u;
        cyc -= 20480u;
    }
    uint8_t k = (uint8_t)((hibit << 7) |
                          (((cyc >> 14) & 1u) << 6) |
                          (((cyc >> 13) & 1u) << 5) |
                          (((cyc >> 11) & 1u) << 4) |
                          0x0Eu);
    return (uint8_t)((k & 0xD7u) | ((k & 0x08u) << 2) | ((k & 0x20u) >> 2));
}

static uint8_t snd_hw_read(Z80CPU *c, uint16_t addr) {
    uint16_t a = addr & 0x7FFFu; /* global_mask(0x7FFF) */
    if (a >= 0x4000u && a < 0x6000u) {
        return c->mem[0x4000u | (a & 0x03FFu)];
    }
    return 0xFFu;
}

static void snd_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    FroggerAudio *a = (FroggerAudio *)c->user;
    uint16_t ad = addr & 0x7FFFu; /* global_mask(0x7FFF) */
    if (ad >= 0x4000u && ad < 0x6000u) {
        c->mem[0x4000u | (ad & 0x03FFu)] = val;
        return;
    }
    if (ad >= 0x6000u) {
        a->filter_ctl = val;
    }
}

static uint8_t snd_port_read(Z80CPU *c, uint16_t port) {
    FroggerAudio *a = (FroggerAudio *)c->user;
    uint8_t p = (uint8_t)(port & 0xFFu);
    if (p & 0x40u) {
        return ay8910_read_data(&a->ay);
    }
    return 0xFFu;
}

static void snd_port_write(Z80CPU *c, uint16_t port, uint8_t val) {
    FroggerAudio *a = (FroggerAudio *)c->user;
    uint8_t p = (uint8_t)(port & 0xFFu);
    if (p & 0x40u) {
        catchup_ay(a, c->cycles);
        ay8910_write_data(&a->ay, val);
        a->ay_writes++;
    } else if (p & 0x80u) {
        ay8910_write_addr(&a->ay, val);
    }
}

static void snd_attach(FroggerAudio *a) {
    a->snd_cpu.user         = a;
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.port_read    = snd_port_read;
    a->snd_cpu.port_write   = snd_port_write;
    a->snd_cpu.ram_exec     = NULL;
    a->snd_cpu.missing_path = "faltantes_frogger_snd.txt";

    memset(a->snd_cpu.page_flags, Z80_PAGE_HW, sizeof(a->snd_cpu.page_flags));
    z80_set_pages(&a->snd_cpu, 0x0000u, 0x1FFFu, Z80_PAGE_ROM);
    z80_set_pages(&a->snd_cpu, 0x4000u, 0x43FFu, Z80_PAGE_RAM);

    a->ay.port_a_r = ay_port_a_r;
    a->ay.port_b_r = ay_port_b_r;
    a->ay.port_a_w = NULL;
    a->ay.port_b_w = NULL;
    a->ay.user     = a;
}

int frogger_audio_load_roms(FroggerAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "frogger.608", a->snd_rom + 0x0000, 0x0800)) return 0;
    if (!load_exact(rom_dir, "frogger.609", a->snd_rom + 0x0800, 0x0800)) return 0;
    if (!load_exact(rom_dir, "frogger.610", a->snd_rom + 0x1000, 0x0800)) return 0;
    memset(a->snd_rom + 0x1800, 0xFF, 0x0800);

    /* decode_frogger_sound: swap D0 and D1 in frogger.608 (0x0000..0x07FF) */
    for (int i = 0; i < 0x0800; i++) {
        uint8_t b = a->snd_rom[i];
        a->snd_rom[i] = (uint8_t)((b & 0xFCu) | ((b & 0x01u) << 1) | ((b & 0x02u) >> 1));
    }

    a->speed_ratio = 1.0;
    a->drc_ratio = 1.0;
    frogger_audio_bind(a);
    frogger_audio_reset(a);
    return 1;
}

void frogger_audio_reset(FroggerAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->snd_rom, sizeof(a->snd_rom));
    z80_reset(&a->snd_cpu);
    a->snd_cpu.im = 1u;
    a->snd_cpu.irq_vec = 0x0038u;

    ay8910_init(&a->ay, FROGGER_AY_CLOCK_HZ);
    snd_attach(a);

    a->sound_latch = 0u;
    a->ppi1_b_prev = 0u;
    a->sys_mute = 0u;
    a->filter_ctl = 0u;
    a->last_main_cyc = 0u;
    a->last_ay_snd_cyc = 0u;
    a->sample_accum = 0.0;
    a->hp_prev_x = 0.0f;
    a->hp_prev_y = 0.0f;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    a->irq_triggers = 0u;
    a->latch_reads = 0u;
    a->ay_writes = 0u;
    a->snd_missing = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;
    frogger_audio_clear_buffers();
}

void frogger_audio_catchup_ctx(FroggerAudio *a, uint64_t main_cyc) {
    if (!a || main_cyc <= a->last_main_cyc) return;
    a->last_main_cyc = main_cyc;
    uint64_t target_snd = (uint64_t)((double)main_cyc * (FROGGER_SND_CLOCK_HZ / FROGGER_MAIN_CLOCK_HZ));

    if (a->snd_cpu.cycles < target_snd) {
        if (!a->snd_cpu.missing_hit) {
            frogger_sound_z80_run(&a->snd_cpu, target_snd);
            if (a->snd_cpu.missing_hit) {
                a->snd_missing++;
                fprintf(stderr, "[SND-MISSING] Frogger sound Z80 PC=0x%04X from 0x%04X\n",
                        (unsigned)a->snd_cpu.missing_key, (unsigned)a->snd_cpu.missing_from_key);
            }
        }
        if (a->snd_cpu.cycles < target_snd) {
            a->snd_cpu.cycles = target_snd;
        }
    }

    catchup_ay(a, target_snd);
}

void frogger_audio_set_latch(FroggerAudio *a, uint64_t main_cyc, uint8_t val) {
    if (!a) return;
    frogger_audio_catchup_ctx(a, main_cyc);
    a->sound_latch = val;
}

void frogger_audio_control_w(FroggerAudio *a, uint64_t main_cyc, uint8_t val) {
    if (!a) return;
    frogger_audio_catchup_ctx(a, main_cyc);
    uint8_t old = a->ppi1_b_prev;
    a->ppi1_b_prev = val;
    /* Konami falling edge on bit 3 triggers IRQ (HOLD_LINE) */
    if ((old & 0x08u) && !(val & 0x08u)) {
        a->snd_cpu.irq_vec = 0x0038u;
        a->snd_cpu.irq_pending = 1u;
        a->irq_triggers++;
    }
    a->sys_mute = (val & 0x10u) ? 1u : 0u;
}

void frogger_audio_save(const FroggerAudio *a, FroggerAudioSave *out) {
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
    out->snd_cycles = a->snd_cpu.cycles;
    memcpy(out->ram, &a->snd_cpu.mem[0x4000], sizeof(out->ram));

    out->ay = a->ay;
    out->ay.port_a_r = NULL; out->ay.port_b_r = NULL;
    out->ay.port_a_w = NULL; out->ay.port_b_w = NULL;
    out->ay.user = NULL;

    out->sound_latch = a->sound_latch;
    out->ppi1_b_prev = a->ppi1_b_prev;
    out->sys_mute = a->sys_mute;
    out->filter_ctl = a->filter_ctl;
    out->last_main_cyc = a->last_main_cyc;
    out->last_ay_snd_cyc = a->last_ay_snd_cyc;
    out->sample_accum = a->sample_accum;
    out->hp_prev_x = a->hp_prev_x;
    out->hp_prev_y = a->hp_prev_y;
}

void frogger_audio_restore(FroggerAudio *a, const FroggerAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->snd_rom, sizeof(a->snd_rom));
    memcpy(&a->snd_cpu.mem[0x4000], in->ram, sizeof(in->ram));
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
    a->snd_cpu.irq_vec = 0x0038u;
    a->snd_cpu.cycles = in->snd_cycles;

    a->ay = in->ay;
    snd_attach(a);

    a->sound_latch = in->sound_latch;
    a->ppi1_b_prev = in->ppi1_b_prev;
    a->sys_mute = in->sys_mute;
    a->filter_ctl = in->filter_ctl;
    a->last_main_cyc = in->last_main_cyc;
    a->last_ay_snd_cyc = in->last_ay_snd_cyc;
    a->sample_accum = in->sample_accum;
    a->hp_prev_x = in->hp_prev_x;
    a->hp_prev_y = in->hp_prev_y;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    frogger_audio_clear_buffers();
}

#ifdef _WIN32
static void clear_waveout(FroggerAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < FROGGER_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

int frogger_audio_open(void) {
    FroggerAudio *a = g_audio;
    if (!a || a->waveout_open) return a ? 1 : 0;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = FROGGER_AUDIO_RATE;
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
    for (int i = 0; i < FROGGER_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(FROGGER_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void frogger_audio_close(void) {
    FroggerAudio *a = g_audio;
    if (!a || !a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < FROGGER_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

int frogger_audio_is_open(void) {
    return (g_audio && g_audio->waveout_open) ? 1 : 0;
}

void frogger_audio_clear_buffers(void) {
    if (g_audio) clear_waveout(g_audio);
}

void frogger_audio_submit(void) {
    FroggerAudio *a = g_audio;
    if (!a) return;
    if (a->capture_cb && a->pcm_count > 0) {
        a->capture_cb(a->capture_user, a->pcm_buf, a->pcm_count);
    }
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < FROGGER_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % FROGGER_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > FROGGER_WAVEOUT_SAMPLES) ? FROGGER_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % FROGGER_WAVEOUT_BUFS;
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
int  frogger_audio_open(void)          { return 0; }
void frogger_audio_close(void)         {}
int  frogger_audio_is_open(void)       { return 0; }
void frogger_audio_clear_buffers(void) { if (g_audio) g_audio->pcm_count = 0; }
void frogger_audio_submit(void) {
    if (g_audio) {
        if (g_audio->capture_cb && g_audio->pcm_count > 0) {
            g_audio->capture_cb(g_audio->capture_user, g_audio->pcm_buf, g_audio->pcm_count);
        }
        g_audio->pcm_count = 0;
    }
}
#endif

void frogger_audio_set_muted(int muted) {
    if (g_audio) g_audio->muted = muted ? 1 : 0;
}

int frogger_audio_is_muted(void) {
    return g_audio ? g_audio->muted : 1;
}

void frogger_audio_catchup(uint64_t main_cyc) {
    if (g_audio) frogger_audio_catchup_ctx(g_audio, main_cyc);
}

void frogger_audio_set_speed(double r) {
    if (!g_audio) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio->speed_ratio = r;
}

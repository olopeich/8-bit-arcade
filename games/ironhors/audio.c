#include "audio.h"
#include "z80_sound_gen.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Exact Iron Horse clocks from MAME src/mame/konami/ironhors.cpp:
 *   XTAL          = 18.432 MHz
 *   Main MC6809E  = 18.432 / 12 = 1.536 MHz
 *   Sound Z80     = 18.432 / 6  = 3.072 MHz (exact 2x main MC6809 cycles)
 *   YM2203 OPN    = 18.432 / 6  = 3.072 MHz
 *   Discrete RC   = SSG ch0..2: switchable 1k / 0.22uF (~723 Hz) via Port A bits 2..0
 *                   FM: fixed 1k / 33nF (~4.82 kHz)
 */
#define IRONHORS_Z80_CLOCK_HZ   3072000.0
#define IRONHORS_YM_CLOCK_HZ    3072000.0
#define IRONHORS_Z80_PER_SAMPLE (IRONHORS_Z80_CLOCK_HZ / (double)IRONHORS_AUDIO_RATE)

static IronhorsAudio *g_audio_ctx = NULL;

void ironhors_audio_bind(IronhorsAudio *a) {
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

static void emit_sample(IronhorsAudio *a, float fm, const float ssg[3], float alpha_ssg, float alpha_fm) {
    uint8_t pa = a->ym.regs[0x0E];
    int sw[3];
    sw[0] = (pa & 0x04u) != 0u;
    sw[1] = (pa & 0x02u) != 0u;
    sw[2] = (pa & 0x01u) != 0u;

    for (int i = 0; i < 3; i++) {
        if (sw[i]) {
            a->lp_ssg[i] += alpha_ssg * (ssg[i] - a->lp_ssg[i]);
        } else {
            a->lp_ssg[i] = ssg[i];
        }
    }
    a->lp_fm += alpha_fm * (fm - a->lp_fm);

    float raw = 0.70f * (a->lp_ssg[0] + a->lp_ssg[1] + a->lp_ssg[2]) + 0.55f * a->lp_fm;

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

    if (!a->muted && a->pcm_count < IRONHORS_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

static void catchup_ym(IronhorsAudio *a, uint64_t target_z80_cyc) {
    if (target_z80_cyc <= a->last_ym_z80_cyc) {
        return;
    }
    uint64_t dz = target_z80_cyc - a->last_ym_z80_cyc;
    a->last_ym_z80_cyc = target_z80_cyc;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double z80_per_samp = IRONHORS_Z80_PER_SAMPLE * spd * ratio;
    double eff_out_rate = (double)IRONHORS_AUDIO_RATE / (spd * ratio);

    float alpha_ssg = 1.0f - expf(-1.0f / (float)(1000.0 * 0.22e-6 * eff_out_rate));
    float alpha_fm  = 1.0f - expf(-1.0f / (float)(1000.0 * 33e-9   * eff_out_rate));

    a->sample_accum += (double)dz;
    while (a->sample_accum >= z80_per_samp) {
        a->sample_accum -= z80_per_samp;
        float fm = 0.0f;
        float ssg[3] = { 0.0f, 0.0f, 0.0f };
        ym2203_render_channels(&a->ym, IRONHORS_YM_CLOCK_HZ, eff_out_rate, &fm, ssg);
        emit_sample(a, fm, ssg, alpha_ssg, alpha_fm);
    }
}

static uint8_t snd_hw_read(Z80CPU *c, uint16_t addr) {
    IronhorsAudio *a = (IronhorsAudio *)c->user;
    if (addr == 0x8000u) {
        return a->sound_latch;
    }
    return 0xFFu;
}

static void snd_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    (void)c;
    (void)addr;
    (void)val;
}

static uint8_t snd_port_read(Z80CPU *c, uint16_t port) {
    IronhorsAudio *a = (IronhorsAudio *)c->user;
    uint8_t p = (uint8_t)(port & 0xFFu);
    if (p == 0x00u || p == 0x01u) {
        catchup_ym(a, c->cycles);
        return ym2203_read(&a->ym, p & 1u);
    }
    return 0xFFu;
}

static void snd_port_write(Z80CPU *c, uint16_t port, uint8_t val) {
    IronhorsAudio *a = (IronhorsAudio *)c->user;
    uint8_t p = (uint8_t)(port & 0xFFu);
    if (p == 0x00u || p == 0x01u) {
        catchup_ym(a, c->cycles);
        ym2203_write(&a->ym, p & 1u, val);
    }
}

static void snd_attach(IronhorsAudio *a) {
    a->snd_cpu.user         = a;
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.port_read    = snd_port_read;
    a->snd_cpu.port_write   = snd_port_write;
    a->snd_cpu.ram_exec     = NULL;
    a->snd_cpu.missing_path = NULL;

    /* MAME ironhors.cpp:567-578 slave_map */
    z80_set_pages(&a->snd_cpu, 0x0000u, 0x3FFFu, Z80_PAGE_ROM);
    z80_set_pages(&a->snd_cpu, 0x4000u, 0x43FFu, Z80_PAGE_RAM);
    z80_set_pages(&a->snd_cpu, 0x4400u, 0xFFFFu, Z80_PAGE_HW);
}

int ironhors_audio_load_roms(IronhorsAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "10c_h01.bin", a->rom, sizeof(a->rom))) {
        return 0;
    }
    ym2203_init_tables();
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    ironhors_audio_reset(a);
    return 1;
}

void ironhors_audio_reset(IronhorsAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->rom, sizeof(a->rom));
    z80_reset(&a->snd_cpu);
    a->snd_cpu.im = 1u;
    a->snd_cpu.irq_vec = 0x0038u;
    snd_attach(a);

    ym2203_reset(&a->ym);

    a->sound_latch = 0x00u;
    a->last_main_cycles = 0u;
    a->last_ym_z80_cyc = 0u;
    a->sample_accum = 0.0;
    a->lp_ssg[0] = 0.0f;
    a->lp_ssg[1] = 0.0f;
    a->lp_ssg[2] = 0.0f;
    a->lp_fm = 0.0f;
    a->hp_prev_x = 0.0f;
    a->hp_prev_y = 0.0f;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    a->snd_irqs = 0u;
    a->snd_missing = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;
    ironhors_audio_clear_buffers_ctx(a);
}

void ironhors_audio_catchup_ctx(IronhorsAudio *a, uint64_t main_cycles) {
    if (!a || !a->enabled) {
        return;
    }
    if (main_cycles <= a->last_main_cycles) {
        return;
    }
    a->last_main_cycles = main_cycles;
    uint64_t target_z80 = main_cycles * 2u;

    if (a->snd_cpu.cycles < target_z80) {
        if (!a->snd_cpu.missing_hit) {
            ironhors_sound_z80_run(&a->snd_cpu, target_z80);
            if (a->snd_cpu.missing_hit) {
                a->snd_missing++;
                fprintf(stderr, "[WARN] Iron Horse sound Z80 missing PC=0x%04X from 0x%04X\n",
                        (unsigned)a->snd_cpu.missing_pc, (unsigned)a->snd_cpu.missing_from);
            }
        } else {
            a->snd_cpu.cycles = target_z80;
        }
        if (a->snd_cpu.cycles < target_z80) {
            a->snd_cpu.cycles = target_z80;
        }
    }

    catchup_ym(a, target_z80);
}

void ironhors_audio_latch_w(IronhorsAudio *a, uint64_t main_cycles, uint8_t val) {
    if (!a) return;
    ironhors_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
}

void ironhors_audio_irq_trigger(IronhorsAudio *a, uint64_t main_cycles) {
    if (!a) return;
    ironhors_audio_catchup_ctx(a, main_cycles);
    a->snd_cpu.irq_vec = 0x0038u;
    a->snd_cpu.irq_pending = 1u;
    a->snd_irqs++;
}

void ironhors_audio_save(const IronhorsAudio *a, IronhorsAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->af = a->snd_cpu.af; out->bc = a->snd_cpu.bc; out->de = a->snd_cpu.de; out->hl = a->snd_cpu.hl;
    out->af2 = a->snd_cpu.af2; out->bc2 = a->snd_cpu.bc2; out->de2 = a->snd_cpu.de2; out->hl2 = a->snd_cpu.hl2;
    out->ix = a->snd_cpu.ix; out->iy = a->snd_cpu.iy;
    out->sp = a->snd_cpu.sp; out->pc = a->snd_cpu.pc;
    out->i = a->snd_cpu.i; out->r = a->snd_cpu.r;
    out->iff1 = a->snd_cpu.iff1; out->iff2 = a->snd_cpu.iff2;
    out->im = a->snd_cpu.im; out->halted = a->snd_cpu.halted;
    out->irq_pending = a->snd_cpu.irq_pending; out->ei_delay = a->snd_cpu.ei_delay;
    out->snd_cycles = a->snd_cpu.cycles;
    memcpy(out->ram, &a->snd_cpu.mem[0x4000], sizeof(out->ram));
    out->ym = a->ym;
    out->sound_latch = a->sound_latch;
    out->last_main_cycles = a->last_main_cycles;
    out->last_ym_z80_cyc = a->last_ym_z80_cyc;
    out->sample_accum = a->sample_accum;
    out->lp_ssg[0] = a->lp_ssg[0];
    out->lp_ssg[1] = a->lp_ssg[1];
    out->lp_ssg[2] = a->lp_ssg[2];
    out->lp_fm = a->lp_fm;
    out->hp_prev_x = a->hp_prev_x;
    out->hp_prev_y = a->hp_prev_y;
}

void ironhors_audio_restore(IronhorsAudio *a, const IronhorsAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->rom, sizeof(a->rom));
    memcpy(&a->snd_cpu.mem[0x4000], in->ram, sizeof(in->ram));
    a->snd_cpu.af = in->af; a->snd_cpu.bc = in->bc; a->snd_cpu.de = in->de; a->snd_cpu.hl = in->hl;
    a->snd_cpu.af2 = in->af2; a->snd_cpu.bc2 = in->bc2; a->snd_cpu.de2 = in->de2; a->snd_cpu.hl2 = in->hl2;
    a->snd_cpu.ix = in->ix; a->snd_cpu.iy = in->iy;
    a->snd_cpu.sp = in->sp; a->snd_cpu.pc = in->pc;
    a->snd_cpu.i = in->i; a->snd_cpu.r = in->r;
    a->snd_cpu.iff1 = in->iff1; a->snd_cpu.iff2 = in->iff2;
    a->snd_cpu.im = in->im; a->snd_cpu.halted = in->halted;
    a->snd_cpu.irq_pending = in->irq_pending; a->snd_cpu.ei_delay = in->ei_delay;
    a->snd_cpu.irq_vec = 0x0038u;
    a->snd_cpu.cycles = in->snd_cycles;
    snd_attach(a);

    a->ym = in->ym;
    a->sound_latch = in->sound_latch;
    a->last_main_cycles = in->last_main_cycles;
    a->last_ym_z80_cyc = in->last_ym_z80_cyc;
    a->sample_accum = in->sample_accum;
    a->lp_ssg[0] = in->lp_ssg[0];
    a->lp_ssg[1] = in->lp_ssg[1];
    a->lp_ssg[2] = in->lp_ssg[2];
    a->lp_fm = in->lp_fm;
    a->hp_prev_x = in->hp_prev_x;
    a->hp_prev_y = in->hp_prev_y;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    ironhors_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int ironhors_audio_open_waveout(IronhorsAudio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = IRONHORS_AUDIO_RATE;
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
    for (int i = 0; i < IRONHORS_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(IRONHORS_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void ironhors_audio_close_waveout(IronhorsAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < IRONHORS_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void ironhors_audio_clear_buffers_ctx(IronhorsAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < IRONHORS_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void ironhors_audio_submit_ctx(IronhorsAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < IRONHORS_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % IRONHORS_WAVEOUT_BUFS;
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
        int chunk = (remain > IRONHORS_WAVEOUT_SAMPLES) ? IRONHORS_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % IRONHORS_WAVEOUT_BUFS;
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
int  ironhors_audio_open_waveout(IronhorsAudio *a) { (void)a; return 0; }
void ironhors_audio_close_waveout(IronhorsAudio *a) { (void)a; }
void ironhors_audio_clear_buffers_ctx(IronhorsAudio *a) { a->pcm_count = 0; }
void ironhors_audio_submit_ctx(IronhorsAudio *a) { a->pcm_count = 0; }
#endif

/* Driver-level global wrappers */
int  ironhors_audio_open(void)            { return g_audio_ctx ? ironhors_audio_open_waveout(g_audio_ctx) : 0; }
void ironhors_audio_close(void)           { if (g_audio_ctx) ironhors_audio_close_waveout(g_audio_ctx); }
void ironhors_audio_set_muted(int muted)  { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  ironhors_audio_is_muted(void)        { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void ironhors_audio_clear_buffers(void)   { if (g_audio_ctx) ironhors_audio_clear_buffers_ctx(g_audio_ctx); }
void ironhors_audio_catchup(uint64_t cyc) { if (g_audio_ctx) ironhors_audio_catchup_ctx(g_audio_ctx, cyc); }
void ironhors_audio_submit(void)          { if (g_audio_ctx) ironhors_audio_submit_ctx(g_audio_ctx); }
void ironhors_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

#include "audio.h"
#include "z80_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Bomb Jack clocks from MAME src/mame/tecmo/bombjack.cpp:
 *   Main Z80  = 4,000,000 Hz (CLOCK_X1)
 *   Sound Z80 = 3,000,000 Hz (CLOCK_X2 / 4) -> exact ratio 3/4 of Main Z80
 *   3x AY-3-8910 = 1,500,000 Hz each (CLOCK_X2 / 8)
 */
#define BOMBJACK_SND_CLOCK_HZ   3000000.0
#define BOMBJACK_AY_CLOCK_HZ    1500000u
#define BOMBJACK_CYC_PER_SAMPLE (BOMBJACK_SND_CLOCK_HZ / (double)BOMBJACK_AUDIO_RATE)

static BombjackAudio *g_audio_ctx = NULL;

void bombjack_audio_bind(BombjackAudio *a) {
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

static void emit_sample(BombjackAudio *a, float raw) {
    /* 1st-order DC-blocking high-pass filter (~28 Hz at 44.1 kHz) */
    float y = raw - a->hp_prev_x + 0.996f * a->hp_prev_y;
    a->hp_prev_x = raw;
    a->hp_prev_y = y;

    /* 3x AY-3-8910 average in [-1, 1]; scale to int16 with headroom */
    float scaled = y * 22000.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < BOMBJACK_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

static void catchup_ay(BombjackAudio *a, uint64_t target_snd_cyc) {
    if (target_snd_cyc <= a->last_ay_snd_cyc) {
        return;
    }
    uint64_t ds = target_snd_cyc - a->last_ay_snd_cyc;
    a->last_ay_snd_cyc = target_snd_cyc;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = BOMBJACK_CYC_PER_SAMPLE * spd * ratio;
    double eff_rate = (double)BOMBJACK_AUDIO_RATE / (spd * ratio);

    a->sample_accum += (double)ds;
    while (a->sample_accum >= cyc_per_samp) {
        a->sample_accum -= cyc_per_samp;
        float s0 = ay8910_sample(&a->ay[0], eff_rate);
        float s1 = ay8910_sample(&a->ay[1], eff_rate);
        float s2 = ay8910_sample(&a->ay[2], eff_rate);
        emit_sample(a, (s0 + s1 + s2) * (1.0f / 3.0f));
    }
}

static uint8_t snd_hw_read(Z80CPU *c, uint16_t addr) {
    BombjackAudio *a = (BombjackAudio *)c->user;
    uint16_t m = addr & 0x7FFFu; /* global_mask(0x7fff) */

    if (m < 0x4000u) {
        return c->mem[m];
    }
    if (m < 0x6000u) {
        return c->mem[0x4000u | (m & 0x07FFu)];
    }
    /* 0x6000..0x7FFF: soundlatch_r() clears the latch on read */
    uint8_t val = a->sound_latch;
    a->sound_latch = 0x00u;
    a->latch_reads++;
    return val;
}

static void snd_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    uint16_t m = addr & 0x7FFFu;
    if (m >= 0x4000u && m < 0x6000u) {
        c->mem[0x4000u | (m & 0x07FFu)] = val;
    }
}

static uint8_t snd_port_read(Z80CPU *c, uint16_t port) {
    BombjackAudio *a = (BombjackAudio *)c->user;
    uint8_t p = (uint8_t)(port & 0x91u); /* mirror(0x6e) */
    switch (p) {
        case 0x01u: return ay8910_read_data(&a->ay[0]);
        case 0x11u: return ay8910_read_data(&a->ay[1]);
        case 0x81u: return ay8910_read_data(&a->ay[2]);
        default:    return 0xFFu;
    }
}

static void snd_port_write(Z80CPU *c, uint16_t port, uint8_t val) {
    BombjackAudio *a = (BombjackAudio *)c->user;
    uint8_t p = (uint8_t)(port & 0x91u); /* mirror(0x6e) */
    switch (p) {
        case 0x00u: ay8910_write_addr(&a->ay[0], val); break;
        case 0x01u:
            catchup_ay(a, c->cycles);
            ay8910_write_data(&a->ay[0], val);
            a->ay_writes++;
            break;
        case 0x10u: ay8910_write_addr(&a->ay[1], val); break;
        case 0x11u:
            catchup_ay(a, c->cycles);
            ay8910_write_data(&a->ay[1], val);
            a->ay_writes++;
            break;
        case 0x80u: ay8910_write_addr(&a->ay[2], val); break;
        case 0x81u:
            catchup_ay(a, c->cycles);
            ay8910_write_data(&a->ay[2], val);
            a->ay_writes++;
            break;
        default:
            break;
    }
}

static void snd_attach(BombjackAudio *a) {
    a->snd_cpu.user         = a;
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.port_read    = snd_port_read;
    a->snd_cpu.port_write   = snd_port_write;
    a->snd_cpu.ram_exec     = NULL;
    a->snd_cpu.missing_path = NULL;

    /* MAME bombjack.cpp bombjack_audio_map (global_mask 0x7FFF) */
    z80_set_pages(&a->snd_cpu, 0x0000u, 0x3FFFu, Z80_PAGE_ROM);
    z80_set_pages(&a->snd_cpu, 0x4000u, 0x47FFu, Z80_PAGE_RAM);
    z80_set_pages(&a->snd_cpu, 0x4800u, 0xFFFFu, Z80_PAGE_HW);
}

int bombjack_audio_load_roms(BombjackAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "01_h03t.bin", a->rom, sizeof(a->rom))) {
        return 0;
    }
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    bombjack_audio_reset(a);
    return 1;
}

void bombjack_audio_reset(BombjackAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->rom, sizeof(a->rom));
    memset(&a->snd_cpu.mem[0x2000], 0xFF, 0x2000);
    z80_reset(&a->snd_cpu);
    snd_attach(a);

    for (int i = 0; i < 3; i++) {
        ay8910_init(&a->ay[i], BOMBJACK_AY_CLOCK_HZ);
    }

    a->sound_latch = 0x00u;
    a->last_main_cycles = 0u;
    a->last_ay_snd_cyc = 0u;
    a->sample_accum = 0.0;
    a->hp_prev_x = 0.0f;
    a->hp_prev_y = 0.0f;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    a->snd_nmis = 0u;
    a->latch_reads = 0u;
    a->ay_writes = 0u;
    a->snd_missing = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;
    bombjack_audio_clear_buffers_ctx(a);
}

void bombjack_audio_catchup_ctx(BombjackAudio *a, uint64_t main_cycles) {
    if (!a || !a->enabled) {
        return;
    }
    if (main_cycles <= a->last_main_cycles) {
        return;
    }
    a->last_main_cycles = main_cycles;
    uint64_t target_snd = (main_cycles * 3u) / 4u; /* 3 MHz vs 4 MHz */

    if (a->snd_cpu.cycles < target_snd) {
        if (!a->snd_cpu.missing_hit) {
            bombjack_sound_z80_run(&a->snd_cpu, target_snd);
            if (a->snd_cpu.missing_hit) {
                a->snd_missing++;
                fprintf(stderr, "[WARN] Bomb Jack sound Z80 missing PC=0x%04X from 0x%04X\n",
                        (unsigned)a->snd_cpu.missing_pc, (unsigned)a->snd_cpu.missing_from);
            }
        } else {
            a->snd_cpu.cycles = target_snd;
        }
        if (a->snd_cpu.cycles < target_snd) {
            a->snd_cpu.cycles = target_snd;
        }
    }

    catchup_ay(a, target_snd);
}

void bombjack_audio_latch_w(BombjackAudio *a, uint64_t main_cycles, uint8_t val) {
    if (!a) return;
    bombjack_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
}

void bombjack_audio_vblank_nmi(BombjackAudio *a, uint64_t main_cycles) {
    if (!a) return;
    bombjack_audio_catchup_ctx(a, main_cycles);
    a->snd_cpu.nmi_pending = 1u;
    a->snd_nmis++;
}

void bombjack_audio_save(const BombjackAudio *a, BombjackAudioSave *out) {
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
    for (int i = 0; i < 3; i++) {
        out->ay[i] = a->ay[i];
        out->ay[i].port_a_w = NULL;
        out->ay[i].port_b_w = NULL;
        out->ay[i].user = NULL;
    }
    out->sound_latch = a->sound_latch;
    out->last_main_cycles = a->last_main_cycles;
    out->last_ay_snd_cyc = a->last_ay_snd_cyc;
    out->sample_accum = a->sample_accum;
    out->hp_prev_x = a->hp_prev_x;
    out->hp_prev_y = a->hp_prev_y;
}

void bombjack_audio_restore(BombjackAudio *a, const BombjackAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->rom, sizeof(a->rom));
    memset(&a->snd_cpu.mem[0x2000], 0xFF, 0x2000);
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
    a->snd_cpu.cycles = in->snd_cycles;
    snd_attach(a);

    for (int i = 0; i < 3; i++) {
        a->ay[i] = in->ay[i];
        a->ay[i].port_a_w = NULL;
        a->ay[i].port_b_w = NULL;
        a->ay[i].user = NULL;
    }

    a->sound_latch = in->sound_latch;
    a->last_main_cycles = in->last_main_cycles;
    a->last_ay_snd_cyc = in->last_ay_snd_cyc;
    a->sample_accum = in->sample_accum;
    a->hp_prev_x = in->hp_prev_x;
    a->hp_prev_y = in->hp_prev_y;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    bombjack_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int bombjack_audio_open_waveout(BombjackAudio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = BOMBJACK_AUDIO_RATE;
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
    for (int i = 0; i < BOMBJACK_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(BOMBJACK_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void bombjack_audio_close_waveout(BombjackAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < BOMBJACK_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void bombjack_audio_clear_buffers_ctx(BombjackAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < BOMBJACK_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void bombjack_audio_submit_ctx(BombjackAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < BOMBJACK_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % BOMBJACK_WAVEOUT_BUFS;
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
        int chunk = (remain > BOMBJACK_WAVEOUT_SAMPLES) ? BOMBJACK_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % BOMBJACK_WAVEOUT_BUFS;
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
int  bombjack_audio_open_waveout(BombjackAudio *a) { (void)a; return 0; }
void bombjack_audio_close_waveout(BombjackAudio *a) { (void)a; }
void bombjack_audio_clear_buffers_ctx(BombjackAudio *a) { a->pcm_count = 0; }
void bombjack_audio_submit_ctx(BombjackAudio *a) { a->pcm_count = 0; }
#endif

/* Driver-level global wrappers */
int  bombjack_audio_open(void)            { return g_audio_ctx ? bombjack_audio_open_waveout(g_audio_ctx) : 0; }
void bombjack_audio_close(void)           { if (g_audio_ctx) bombjack_audio_close_waveout(g_audio_ctx); }
void bombjack_audio_set_muted(int muted)  { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  bombjack_audio_is_muted(void)        { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void bombjack_audio_clear_buffers(void)   { if (g_audio_ctx) bombjack_audio_clear_buffers_ctx(g_audio_ctx); }
void bombjack_audio_catchup(uint64_t cyc) { if (g_audio_ctx) bombjack_audio_catchup_ctx(g_audio_ctx, cyc); }
void bombjack_audio_submit(void)          { if (g_audio_ctx) bombjack_audio_submit_ctx(g_audio_ctx); }
void bombjack_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

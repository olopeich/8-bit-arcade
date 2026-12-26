#include "audio.h"
#include "z80_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Choplifter (Sega System 2) clocks from MAME src/mame/sega/system1.cpp:
 *   MASTER_CLOCK = 20.000 MHz
 *   SOUND_CLOCK  =  8.000 MHz
 *   Main Z80     = MASTER_CLOCK / 5 = 4,000,000 Hz
 *   Sound Z80    = SOUND_CLOCK  / 2 = 4,000,000 Hz (1:1 with Main Z80)
 *   sn1 (0xA000) = SOUND_CLOCK  / 4 = 2,000,000 Hz (1 tick / 32 Z80 cycles, gain 0.40)
 *   sn2 (0xC000) = SOUND_CLOCK  / 2 = 4,000,000 Hz (1 tick / 16 Z80 cycles, gain 0.60)
 */
#define CHPLFTB_Z80_CLOCK_HZ   4000000.0
#define CHPLFTB_TICK_RATE_HZ   (CHPLFTB_Z80_CLOCK_HZ / 16.0)
#define CHPLFTB_TICKS_PER_SAMP (CHPLFTB_TICK_RATE_HZ / (double)CHPLFTB_AUDIO_RATE)

static ChplftbAudio *g_audio_ctx = NULL;

void chplftb_audio_bind(ChplftbAudio *a) {
    g_audio_ctx = a;
}

void chplftb_audio_set_ack_cb(ChplftbAudio *a, ChplftbAckCb cb, void *user) {
    if (!a) return;
    a->on_ack = cb;
    a->ack_user = user;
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

static void emit_sample(ChplftbAudio *a, float raw) {
    if (a->hw_mute) {
        raw = 0.0f;
    }

    /* 1st-order DC-blocking high-pass filter (~20 Hz at 44.1 kHz) */
    float y = raw - a->hp_prev_x + 0.997f * a->hp_prev_y;
    a->hp_prev_x = raw;
    a->hp_prev_y = y;

    /* Weighted unipolar dual SN76489A (0.40 + 0.60 = 1.00); compensate half-swing vs bipolar */
    float scaled = y * 1.60f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < CHPLFTB_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

static void catchup_psg(ChplftbAudio *a, uint64_t target_z80_cyc) {
    if (target_z80_cyc <= a->last_psg_z80_cyc) {
        return;
    }
    uint64_t dz = target_z80_cyc - a->last_psg_z80_cyc;
    a->last_psg_z80_cyc = target_z80_cyc;

    uint64_t total = (uint64_t)a->psg_rem + dz;
    uint64_t ticks = total >> 4;
    a->psg_rem = (uint32_t)(total & 15u);
    if (ticks == 0u) {
        return;
    }

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double ticks_per_samp = CHPLFTB_TICKS_PER_SAMP * spd * ratio;

    for (uint64_t t = 0; t < ticks; t++) {
        /* sn2 runs at CLK (every 16 Z80 cycles); sn1 runs at CLK/2 (every 32 cycles) */
        a->sn2_last = sn76489_step(&a->sn2);
        a->sn1_div ^= 1u;
        if (a->sn1_div == 0u) {
            a->sn1_last = sn76489_step(&a->sn1);
        }

        a->mix_sum += 0.40 * (double)a->sn1_last + 0.60 * (double)a->sn2_last;
        a->mix_cnt++;
        a->sample_accum += 1.0;

        while (a->sample_accum >= ticks_per_samp) {
            a->sample_accum -= ticks_per_samp;
            float raw = (a->mix_cnt > 0u) ? (float)(a->mix_sum / (double)a->mix_cnt) : 0.0f;
            a->mix_sum = 0.0;
            a->mix_cnt = 0u;
            emit_sample(a, raw);
        }
    }
}

static uint8_t snd_hw_read(Z80CPU *c, uint16_t addr) {
    ChplftbAudio *a = (ChplftbAudio *)c->user;
    if (addr >= 0x8800u && addr <= 0x9FFFu) {
        return c->mem[0x8000u | (addr & 0x07FFu)];
    }
    if (addr >= 0xE000u) {
        a->latch_reads++;
        if (a->on_ack) {
            a->on_ack(a->ack_user);
        }
        return a->sound_latch;
    }
    return 0xFFu;
}

static void snd_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    ChplftbAudio *a = (ChplftbAudio *)c->user;
    if (addr >= 0x8800u && addr <= 0x9FFFu) {
        c->mem[0x8000u | (addr & 0x07FFu)] = val;
        return;
    }
    if (addr >= 0xA000u && addr <= 0xBFFFu) {
        catchup_psg(a, c->cycles);
        sn76489_write(&a->sn1, val);
        c->cycles += 64u; /* /READY wait: 32 SN1 clocks @ 2 MHz = 64 Z80 cycles @ 4 MHz */
        return;
    }
    if (addr >= 0xC000u && addr <= 0xDFFFu) {
        catchup_psg(a, c->cycles);
        sn76489_write(&a->sn2, val);
        c->cycles += 32u; /* /READY wait: 32 SN2 clocks @ 4 MHz = 32 Z80 cycles @ 4 MHz */
        return;
    }
}

static uint8_t snd_port_read(Z80CPU *c, uint16_t port) {
    (void)c;
    (void)port;
    return 0xFFu;
}

static void snd_port_write(Z80CPU *c, uint16_t port, uint8_t val) {
    (void)c;
    (void)port;
    (void)val;
}

static void snd_attach(ChplftbAudio *a) {
    a->snd_cpu.user         = a;
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.port_read    = snd_port_read;
    a->snd_cpu.port_write   = snd_port_write;
    a->snd_cpu.ram_exec     = NULL;
    a->snd_cpu.missing_path = NULL;

    /* MAME system1.cpp:850-857 sound_map */
    z80_set_pages(&a->snd_cpu, 0x0000u, 0x7FFFu, Z80_PAGE_ROM);
    z80_set_pages(&a->snd_cpu, 0x8000u, 0x87FFu, Z80_PAGE_RAM);
    z80_set_pages(&a->snd_cpu, 0x8800u, 0xFFFFu, Z80_PAGE_HW);
}

int chplftb_audio_load_roms(ChplftbAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "epr-7130.126", a->rom, sizeof(a->rom))) {
        return 0;
    }
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    chplftb_audio_reset(a);
    return 1;
}

void chplftb_audio_reset(ChplftbAudio *a) {
    /* NOTE: Do NOT memset(a, 0, sizeof(*a)) here — preserve waveOut handles,
     * buffers, ROM, callbacks, enabled, muted, and speed_ratio across resets. */
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->rom, sizeof(a->rom));
    z80_reset(&a->snd_cpu);
    a->snd_cpu.im = 1u;
    a->snd_cpu.irq_vec = 0x0038u;
    snd_attach(a);

    sn76489_init(&a->sn1);
    sn76489_init(&a->sn2);

    a->sound_latch = 0x00u;
    a->hw_mute = 1u; /* Boot writes OUT (0x16), 0 -> muted until game enables PC0=1 */
    a->last_main_cycles = 0u;
    a->last_psg_z80_cyc = 0u;
    a->psg_rem = 0u;
    a->sn1_div = 0u;
    a->sn1_last = 0;
    a->sn2_last = 0;
    a->sample_accum = 0.0;
    a->mix_sum = 0.0;
    a->mix_cnt = 0u;
    a->hp_prev_x = 0.0f;
    a->hp_prev_y = 0.0f;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    a->snd_irqs = 0u;
    a->snd_nmis = 0u;
    a->latch_reads = 0u;
    a->snd_missing = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;
    chplftb_audio_clear_buffers_ctx(a);
}

void chplftb_audio_set_hw_mute(ChplftbAudio *a, uint64_t main_cycles, uint8_t mute) {
    if (!a) return;
    chplftb_audio_catchup_ctx(a, main_cycles);
    a->hw_mute = mute ? 1u : 0u;
}

void chplftb_audio_catchup_ctx(ChplftbAudio *a, uint64_t main_cycles) {
    if (!a || !a->enabled) {
        return;
    }
    if (main_cycles <= a->last_main_cycles) {
        return;
    }
    a->last_main_cycles = main_cycles;
    uint64_t target_z80 = main_cycles; /* Exact 1:1 clock ratio with Main Z80 */

    if (a->snd_cpu.cycles < target_z80) {
        if (!a->snd_cpu.missing_hit) {
            chplftb_sound_z80_run(&a->snd_cpu, target_z80);
            if (a->snd_cpu.missing_hit) {
                a->snd_missing++;
                fprintf(stderr, "[WARN] Choplifter sound Z80 missing PC=0x%04X from 0x%04X\n",
                        (unsigned)a->snd_cpu.missing_pc, (unsigned)a->snd_cpu.missing_from);
            }
        } else {
            a->snd_cpu.cycles = target_z80;
        }
        if (a->snd_cpu.cycles < target_z80) {
            a->snd_cpu.cycles = target_z80;
        }
    }

    catchup_psg(a, target_z80);
}

void chplftb_audio_latch_w(ChplftbAudio *a, uint64_t main_cycles, uint8_t val) {
    if (!a) return;
    chplftb_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
    a->snd_cpu.nmi_pending = 1u;
    a->snd_nmis++;
}

void chplftb_audio_irq_trigger(ChplftbAudio *a, uint64_t main_cycles) {
    if (!a) return;
    chplftb_audio_catchup_ctx(a, main_cycles);
    a->snd_cpu.irq_vec = 0x0038u;
    a->snd_cpu.irq_pending = 1u;
    a->snd_irqs++;
}

void chplftb_audio_save(const ChplftbAudio *a, ChplftbAudioSave *out) {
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
    memcpy(out->ram, &a->snd_cpu.mem[0x8000], sizeof(out->ram));
    out->sn1_st = a->sn1.st;
    out->sn2_st = a->sn2.st;
    out->sound_latch = a->sound_latch;
    out->hw_mute = a->hw_mute;
    out->last_main_cycles = a->last_main_cycles;
    out->last_psg_z80_cyc = a->last_psg_z80_cyc;
    out->psg_rem = a->psg_rem;
    out->sn1_div = a->sn1_div;
    out->sn1_last = a->sn1_last;
    out->sn2_last = a->sn2_last;
    out->sample_accum = a->sample_accum;
    out->mix_sum = a->mix_sum;
    out->mix_cnt = a->mix_cnt;
    out->hp_prev_x = a->hp_prev_x;
    out->hp_prev_y = a->hp_prev_y;
}

void chplftb_audio_restore(ChplftbAudio *a, const ChplftbAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->rom, sizeof(a->rom));
    memcpy(&a->snd_cpu.mem[0x8000], in->ram, sizeof(in->ram));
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
    snd_attach(a);

    sn76489_init(&a->sn1);
    sn76489_init(&a->sn2);
    a->sn1.st = in->sn1_st;
    a->sn2.st = in->sn2_st;

    a->sound_latch = in->sound_latch;
    a->hw_mute = in->hw_mute;
    a->last_main_cycles = in->last_main_cycles;
    a->last_psg_z80_cyc = in->last_psg_z80_cyc;
    a->psg_rem = in->psg_rem;
    a->sn1_div = in->sn1_div;
    a->sn1_last = in->sn1_last;
    a->sn2_last = in->sn2_last;
    a->sample_accum = in->sample_accum;
    a->mix_sum = in->mix_sum;
    a->mix_cnt = in->mix_cnt;
    a->hp_prev_x = in->hp_prev_x;
    a->hp_prev_y = in->hp_prev_y;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    chplftb_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int chplftb_audio_open_waveout(ChplftbAudio *a) {
    if (a->waveout_open) {
        return 1;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = CHPLFTB_AUDIO_RATE;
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
    for (int i = 0; i < CHPLFTB_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(CHPLFTB_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void chplftb_audio_close_waveout(ChplftbAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < CHPLFTB_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void chplftb_audio_clear_buffers_ctx(ChplftbAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < CHPLFTB_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void chplftb_audio_submit_ctx(ChplftbAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < CHPLFTB_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % CHPLFTB_WAVEOUT_BUFS;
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
        int chunk = (remain > CHPLFTB_WAVEOUT_SAMPLES) ? CHPLFTB_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % CHPLFTB_WAVEOUT_BUFS;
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
int  chplftb_audio_open_waveout(ChplftbAudio *a) { (void)a; return 0; }
void chplftb_audio_close_waveout(ChplftbAudio *a) { (void)a; }
void chplftb_audio_clear_buffers_ctx(ChplftbAudio *a) { a->pcm_count = 0; }
void chplftb_audio_submit_ctx(ChplftbAudio *a) { a->pcm_count = 0; }
#endif

/* Driver-level global wrappers */
int  chplftb_audio_open(void)            { return g_audio_ctx ? chplftb_audio_open_waveout(g_audio_ctx) : 0; }
void chplftb_audio_close(void)           { if (g_audio_ctx) chplftb_audio_close_waveout(g_audio_ctx); }
void chplftb_audio_set_muted(int muted)  { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  chplftb_audio_is_muted(void)        { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void chplftb_audio_clear_buffers(void)   { if (g_audio_ctx) chplftb_audio_clear_buffers_ctx(g_audio_ctx); }
void chplftb_audio_catchup(uint64_t cyc) { if (g_audio_ctx) chplftb_audio_catchup_ctx(g_audio_ctx, cyc); }
void chplftb_audio_submit(void)          { if (g_audio_ctx) chplftb_audio_submit_ctx(g_audio_ctx); }
void chplftb_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

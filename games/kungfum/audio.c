#include "audio.h"
#include "m6803_sound_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Irem M62 Audio clocks from MAME m62.cpp:960 & irem.cpp:403-438:
 *   Main Z80   = 18.432 MHz / 6  = 3,072,000 Hz
 *   M6803 Eclk = 3.579545 MHz / 4 = 894,886.25 Hz
 *   AY-3-8910  = 3.579545 MHz / 4 = 894,886.25 Hz (x2: 45M + 45L)
 *   MSM5205    = 384,000 Hz (x2: master + slave, 4-bit ADPCM)
 */
#define KUNGFUM_MAIN_CLOCK_HZ   (18432000.0 / 6.0)
#define KUNGFUM_SND_CLOCK_HZ    (3579545.0 / 4.0)
#define KUNGFUM_AY_CLOCK_HZ     894886u
#define KUNGFUM_MSM_CLOCK_HZ    384000.0
#define KUNGFUM_MAIN_PER_SAMPLE (KUNGFUM_MAIN_CLOCK_HZ / (double)KUNGFUM_AUDIO_RATE)
#define KUNGFUM_SND_RATIO       (KUNGFUM_SND_CLOCK_HZ / KUNGFUM_MAIN_CLOCK_HZ)

static KungfumAudio *g_audio_ctx = NULL;

void kungfum_audio_bind(KungfumAudio *a) {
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

/* M6803 <-> AY-3-8910 <-> MSM5205 callbacks matching MAME irem.cpp:98-244 */
static uint8_t ay45m_port_a_r(void *user) {
    const KungfumAudio *a = (const KungfumAudio *)user;
    return a->sound_latch;
}

static void ay45m_port_b_w(void *user, uint8_t data) {
    KungfumAudio *a = (KungfumAudio *)user;
    msm5205_playmode_w(&a->msm1, (uint8_t)((data >> 2) & 7u));
    msm5205_playmode_w(&a->msm2, (uint8_t)(((data >> 2) & 4u) | 3u)); /* slave */
    msm5205_reset_w(&a->msm1, (uint8_t)(data & 1u));
    msm5205_reset_w(&a->msm2, (uint8_t)((data >> 1) & 1u));
}

static uint8_t m6803_p1_in(void *user) {
    const KungfumAudio *a = (const KungfumAudio *)user;
    if (a->port2 & 0x08u) return ay8910_read_data(&a->ay_45M);
    if (a->port2 & 0x10u) return ay8910_read_data(&a->ay_45L);
    return 0xFFu;
}

static void m6803_p1_out(void *user, uint8_t val) {
    KungfumAudio *a = (KungfumAudio *)user;
    a->port1 = val;
}

static uint8_t m6803_p2_in(void *user) {
    (void)user;
    return 0x00u;
}

static void m6803_p2_out(void *user, uint8_t val) {
    KungfumAudio *a = (KungfumAudio *)user;
    /* Latch on falling edge of bit 0 (irem.cpp:118-138) */
    if ((a->port2 & 0x01u) && !(val & 0x01u)) {
        if (a->port2 & 0x04u) {
            if (a->port2 & 0x08u) { ay8910_write_addr(&a->ay_45M, a->port1); }
            if (a->port2 & 0x10u) { ay8910_write_addr(&a->ay_45L, a->port1); }
        } else {
            if (a->port2 & 0x08u) { ay8910_write_data(&a->ay_45M, a->port1); a->ay0_wr++; }
            if (a->port2 & 0x10u) { ay8910_write_data(&a->ay_45L, a->port1); a->ay1_wr++; }
        }
    }
    a->port2 = val;
}

static uint8_t m6803_ext_r(void *user, uint16_t addr) {
    const KungfumAudio *a = (const KungfumAudio *)user;
    return a->snd_rom[addr];
}

static void m6803_ext_w(void *user, uint16_t addr, uint8_t val) {
    KungfumAudio *a = (KungfumAudio *)user;
    /* MAME irem.cpp:377-382 m62_sound_map: 0x0800 mirror 0xF7FC */
    if (addr < 0x4000u) {
        switch (addr & 0x0803u) {
            case 0x0800u:
                if (a->sound_latch & 0x80u) {
                    m6803_set_irq(&a->snd_cpu, 0);
                }
                break;
            case 0x0801u:
                msm5205_data_w(&a->msm1, val);
                a->msm1_wr++;
                break;
            case 0x0802u:
                msm5205_data_w(&a->msm2, val);
                a->msm2_wr++;
                break;
            default:
                break;
        }
    }
}

static void attach_callbacks(KungfumAudio *a) {
    a->snd_cpu.rom       = a->snd_rom;
    a->snd_cpu.user      = a;
    a->snd_cpu.p1_in     = m6803_p1_in;
    a->snd_cpu.p1_out    = m6803_p1_out;
    a->snd_cpu.p2_in     = m6803_p2_in;
    a->snd_cpu.p2_out    = m6803_p2_out;
    a->snd_cpu.ext_read  = m6803_ext_r;
    a->snd_cpu.ext_write = m6803_ext_w;

    a->ay_45M.user     = a;
    a->ay_45M.port_a_r = ay45m_port_a_r;
    a->ay_45M.port_b_r = NULL;
    a->ay_45M.port_a_w = NULL;
    a->ay_45M.port_b_w = ay45m_port_b_w;

    a->ay_45L.user     = a;
    a->ay_45L.port_a_r = NULL;
    a->ay_45L.port_b_r = NULL;
    a->ay_45L.port_a_w = NULL;
    a->ay_45L.port_b_w = NULL;
}

static void emit_sample(KungfumAudio *a, float raw) {
    /* 1st-order DC-blocking HPF (~20 Hz at 44.1 kHz) */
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

    if (!a->muted && a->pcm_count < KUNGFUM_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

int kungfum_audio_load_roms(KungfumAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "a-3e-.bin", &a->snd_rom[0xA000], 0x2000)) return 0;
    if (!load_exact(rom_dir, "a-3f-.bin", &a->snd_rom[0xC000], 0x2000)) return 0;
    if (!load_exact(rom_dir, "a-3h-.bin", &a->snd_rom[0xE000], 0x2000)) return 0;
    msm5205_init_tables();
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    a->drc_ratio = 1.0;
    kungfum_audio_reset(a);
    return 1;
}

void kungfum_audio_reset(KungfumAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    a->snd_cpu.rom = a->snd_rom;
    m6803_reset(&a->snd_cpu);
    m6803_set_irq(&a->snd_cpu, 1); /* irem.cpp:74 */

    ay8910_init(&a->ay_45M, KUNGFUM_AY_CLOCK_HZ);
    ay8910_init(&a->ay_45L, KUNGFUM_AY_CLOCK_HZ);
    msm5205_reset(&a->msm1);
    msm5205_reset(&a->msm2);
    msm5205_playmode_w(&a->msm1, 4u); /* S96_4B (4 kHz) */
    msm5205_playmode_w(&a->msm2, 7u); /* SEX_4B (slave) */
    msm5205_reset_w(&a->msm1, 1u);    /* held in reset until M6803 writes AY_45M port B */
    msm5205_reset_w(&a->msm2, 1u);

    a->port1 = 0u;
    a->port2 = 0u;
    a->sound_latch = 0u;
    a->msm_vck = 0u;
    a->vck_accum = 0.0;
    a->last_main_cycles = 0u;
    a->next_sample_cyc = KUNGFUM_MAIN_PER_SAMPLE;
    a->hp_prev_x = 0.0f;
    a->hp_prev_y = 0.0f;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;

    a->snd_irqs = 0u;
    a->snd_nmis = 0u;
    a->snd_missing = 0u;
    a->ay0_wr = 0u;
    a->ay1_wr = 0u;
    a->msm1_wr = 0u;
    a->msm2_wr = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;

    attach_callbacks(a);
    kungfum_audio_clear_buffers_ctx(a);
}

static void run_snd_to(KungfumAudio *a, uint64_t target_snd) {
    if (!a->snd_cpu.missing_hit && a->snd_cpu.cycles < target_snd) {
        kungfum_sound_m6803_run(&a->snd_cpu, target_snd);
        if (a->snd_cpu.missing_hit) {
            a->snd_missing++;
            fprintf(stderr, "[WARN] Kung-Fu Master sound M6803 missing PC=0x%04X from 0x%04X\n",
                    a->snd_cpu.missing_pc, a->snd_cpu.missing_from);
        }
    }
    if (a->snd_cpu.cycles < target_snd) {
        a->snd_cpu.cycles = target_snd;
    }
}

void kungfum_audio_catchup_ctx(KungfumAudio *a, uint64_t main_cycles) {
    if (!a || !a->enabled) {
        return;
    }
    if (main_cycles <= a->last_main_cycles) {
        return;
    }
    a->last_main_cycles = main_cycles;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double main_per_samp = KUNGFUM_MAIN_PER_SAMPLE * spd * ratio;
    double eff_out_rate = (double)KUNGFUM_AUDIO_RATE / ratio;
    double msm_per_samp = KUNGFUM_MSM_CLOCK_HZ / eff_out_rate;

    while (a->next_sample_cyc <= (double)main_cycles) {
        int presc = msm5205_prescaler(&a->msm1);
        if (presc > 0) {
            double half_p = (double)presc * 0.5;
            a->vck_accum += msm_per_samp;
            while (a->vck_accum >= half_p) {
                a->vck_accum -= half_p;
                a->msm_vck ^= 1u;
                if (a->msm_vck) {
                    /* Rising edge: trigger M6803 NMI (irem.cpp:431 NPN inverter) */
                    m6803_set_nmi(&a->snd_cpu, 1);
                    a->snd_nmis++;
                } else {
                    /* Falling edge: clear NMI line and latch/decode next ADPCM nibble */
                    m6803_set_nmi(&a->snd_cpu, 0);
                    msm5205_step_adpcm(&a->msm1);
                    msm5205_step_adpcm(&a->msm2);
                }
            }
        }

        uint64_t target_snd = (uint64_t)(a->next_sample_cyc * KUNGFUM_SND_RATIO);
        run_snd_to(a, target_snd);

        float ay0 = ay8910_sample(&a->ay_45M, eff_out_rate);
        float ay1 = ay8910_sample(&a->ay_45L, eff_out_rate);
        float adp = msm5205_output(&a->msm1) + msm5205_output(&a->msm2);
        emit_sample(a, 0.26f * (ay0 + ay1) + 0.30f * adp);

        a->next_sample_cyc += main_per_samp;
    }

    run_snd_to(a, (uint64_t)((double)main_cycles * KUNGFUM_SND_RATIO));
}

void kungfum_audio_cmd_w(KungfumAudio *a, uint64_t main_cycles, uint8_t val) {
    if (!a) return;
    kungfum_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
    if ((val & 0x80u) == 0u) {
        m6803_set_irq(&a->snd_cpu, 1);
        a->snd_irqs++;
    }
}

void kungfum_audio_save(const KungfumAudio *a, KungfumAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->a = a->snd_cpu.a;
    out->b = a->snd_cpu.b;
    out->cc = a->snd_cpu.cc;
    out->x = a->snd_cpu.x;
    out->s = a->snd_cpu.s;
    out->pc = a->snd_cpu.pc;
    out->wai = a->snd_cpu.wai;
    out->nmi_line = a->snd_cpu.nmi_line;
    out->nmi_pending = a->snd_cpu.nmi_pending;
    out->irq_line = a->snd_cpu.irq_line;
    out->cli_delay = a->snd_cpu.cli_delay;
    out->snd_cycles = a->snd_cpu.cycles;
    memcpy(out->ram, a->snd_cpu.ram, sizeof(out->ram));
    out->p1_ddr = a->snd_cpu.p1_ddr;
    out->p2_ddr = a->snd_cpu.p2_ddr;
    out->p1_data = a->snd_cpu.p1_data;
    out->p2_data = a->snd_cpu.p2_data;
    out->p2_written = a->snd_cpu.p2_written;
    out->port1 = a->port1;
    out->port2 = a->port2;
    out->sound_latch = a->sound_latch;
    out->msm_vck = a->msm_vck;
    out->vck_accum = a->vck_accum;
    out->ay_45M = a->ay_45M;
    out->ay_45M.port_a_r = NULL; out->ay_45M.port_b_r = NULL;
    out->ay_45M.port_a_w = NULL; out->ay_45M.port_b_w = NULL; out->ay_45M.user = NULL;
    out->ay_45L = a->ay_45L;
    out->ay_45L.port_a_r = NULL; out->ay_45L.port_b_r = NULL;
    out->ay_45L.port_a_w = NULL; out->ay_45L.port_b_w = NULL; out->ay_45L.user = NULL;
    out->msm1 = a->msm1;
    out->msm2 = a->msm2;
    out->last_main_cycles = a->last_main_cycles;
    out->next_sample_cyc = a->next_sample_cyc;
    out->hp_prev_x = a->hp_prev_x;
    out->hp_prev_y = a->hp_prev_y;
}

void kungfum_audio_restore(KungfumAudio *a, const KungfumAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    a->snd_cpu.a = in->a;
    a->snd_cpu.b = in->b;
    a->snd_cpu.cc = in->cc;
    a->snd_cpu.x = in->x;
    a->snd_cpu.s = in->s;
    a->snd_cpu.pc = in->pc;
    a->snd_cpu.wai = in->wai;
    a->snd_cpu.nmi_line = in->nmi_line;
    a->snd_cpu.nmi_pending = in->nmi_pending;
    a->snd_cpu.irq_line = in->irq_line;
    a->snd_cpu.cli_delay = in->cli_delay;
    a->snd_cpu.cycles = in->snd_cycles;
    memcpy(a->snd_cpu.ram, in->ram, sizeof(in->ram));
    a->snd_cpu.p1_ddr = in->p1_ddr;
    a->snd_cpu.p2_ddr = in->p2_ddr;
    a->snd_cpu.p1_data = in->p1_data;
    a->snd_cpu.p2_data = in->p2_data;
    a->snd_cpu.p2_written = in->p2_written;
    a->port1 = in->port1;
    a->port2 = in->port2;
    a->sound_latch = in->sound_latch;
    a->msm_vck = in->msm_vck;
    a->vck_accum = in->vck_accum;
    a->ay_45M = in->ay_45M;
    a->ay_45L = in->ay_45L;
    a->msm1 = in->msm1;
    a->msm2 = in->msm2;
    a->last_main_cycles = in->last_main_cycles;
    a->next_sample_cyc = in->next_sample_cyc;
    a->hp_prev_x = in->hp_prev_x;
    a->hp_prev_y = in->hp_prev_y;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;

    attach_callbacks(a);
    kungfum_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int kungfum_audio_open_waveout(KungfumAudio *a) {
    if (a->waveout_open) return 1;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = KUNGFUM_AUDIO_RATE;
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
    for (int i = 0; i < KUNGFUM_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(KUNGFUM_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void kungfum_audio_close_waveout(KungfumAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < KUNGFUM_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void kungfum_audio_clear_buffers_ctx(KungfumAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < KUNGFUM_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void kungfum_audio_submit_ctx(KungfumAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < KUNGFUM_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % KUNGFUM_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > KUNGFUM_WAVEOUT_SAMPLES) ? KUNGFUM_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % KUNGFUM_WAVEOUT_BUFS;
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
int  kungfum_audio_open_waveout(KungfumAudio *a) { (void)a; return 0; }
void kungfum_audio_close_waveout(KungfumAudio *a) { (void)a; }
void kungfum_audio_clear_buffers_ctx(KungfumAudio *a) { a->pcm_count = 0; }
void kungfum_audio_submit_ctx(KungfumAudio *a) { a->pcm_count = 0; }
#endif

int  kungfum_audio_open(void)               { return g_audio_ctx ? kungfum_audio_open_waveout(g_audio_ctx) : 0; }
void kungfum_audio_close(void)              { if (g_audio_ctx) kungfum_audio_close_waveout(g_audio_ctx); }
void kungfum_audio_set_muted(int muted)     { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  kungfum_audio_is_muted(void)           { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void kungfum_audio_clear_buffers(void)      { if (g_audio_ctx) kungfum_audio_clear_buffers_ctx(g_audio_ctx); }
void kungfum_audio_catchup(uint64_t cyc)    { if (g_audio_ctx) kungfum_audio_catchup_ctx(g_audio_ctx, cyc); }
void kungfum_audio_submit(void)             { if (g_audio_ctx) kungfum_audio_submit_ctx(g_audio_ctx); }
void kungfum_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

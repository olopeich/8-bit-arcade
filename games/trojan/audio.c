#include "audio.h"
#include "z80_sound_gen.h"
#include "z80_adpcm_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Trojan clocks from MAME src/mame/capcom/lwings.cpp:478-493, 1200-1259:
 *   Main Z80  = 12 MHz / 4 = 3.000 MHz
 *   Sound Z80 = 12 MHz / 4 = 3.000 MHz (1:1 ratio with main)
 *   ADPCM Z80 = 12 MHz / 4 = 3.000 MHz (1:1 ratio with main, NO RAM)
 *   YM2203 x2 = 12 MHz / 8 = 1.500 MHz each (MMIO 0xE000..0xE001, 0xE002..0xE003)
 *   MSM5205   = 384 kHz (prescaler 96 -> 4 kHz, 48 -> 8 kHz; exact 750 / 375 Z80 cyc/tick)
 */
#define TROJAN_MAIN_CLOCK_HZ   3000000.0
#define TROJAN_YM_CLOCK_HZ     1500000.0
#define TROJAN_MSM_CLOCK_HZ     384000.0
#define TROJAN_MAIN_PER_SAMPLE (TROJAN_MAIN_CLOCK_HZ / (double)TROJAN_AUDIO_RATE)
#define TROJAN_CYC_PER_MSM_CLK (TROJAN_MAIN_CLOCK_HZ / TROJAN_MSM_CLOCK_HZ)

static TrojanAudio *g_audio_ctx = NULL;

void trojan_audio_bind(TrojanAudio *a) {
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

static void emit_sample(TrojanAudio *a, float raw) {
    /* 1st-order DC-blocking HPF (~25 Hz at 44.1 kHz) */
    float y = raw - a->hp_prev_x + 0.996f * a->hp_prev_y;
    a->hp_prev_x = raw;
    a->hp_prev_y = y;

    float scaled = y * 32000.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < TROJAN_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

/* ---- Sound Z80 #1 (tb_02.15h) memory map (lwings.cpp:688-698) ---- */
static uint8_t snd_hw_read(Z80CPU *c, uint16_t addr) {
    TrojanAudio *a = (TrojanAudio *)c->user;
    if (addr == 0xC800u) {
        return a->sound_latch;
    }
    if (addr == 0xE000u || addr == 0xE001u) {
        return ym2203_read(&a->ym[0], (uint8_t)(addr & 1u));
    }
    if (addr == 0xE002u || addr == 0xE003u) {
        return ym2203_read(&a->ym[1], (uint8_t)(addr & 1u));
    }
    /* 0xE006 unused on Trojan (lwings.cpp:1244) */
    return 0xFFu;
}

static void snd_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    TrojanAudio *a = (TrojanAudio *)c->user;
    if (addr == 0xE000u || addr == 0xE001u) {
        ym2203_write(&a->ym[0], (uint8_t)(addr & 1u), val);
    } else if (addr == 0xE002u || addr == 0xE003u) {
        ym2203_write(&a->ym[1], (uint8_t)(addr & 1u), val);
    }
}

static void snd_attach(TrojanAudio *a) {
    a->snd_cpu.user         = a;
    a->snd_cpu.hw_read      = snd_hw_read;
    a->snd_cpu.hw_write     = snd_hw_write;
    a->snd_cpu.port_read    = NULL;
    a->snd_cpu.port_write   = NULL;
    a->snd_cpu.ram_exec     = NULL;
    a->snd_cpu.missing_path = NULL;

    memset(a->snd_cpu.page_flags, Z80_PAGE_HW, sizeof(a->snd_cpu.page_flags));
    z80_set_pages(&a->snd_cpu, 0x0000u, 0x7FFFu, Z80_PAGE_ROM);
    z80_set_pages(&a->snd_cpu, 0xC000u, 0xC7FFu, Z80_PAGE_RAM);
}

/* ---- ADPCM Z80 #2 (tb_01.6d) port map (lwings.cpp:593-601) ---- */
static uint8_t adp_port_read(Z80CPU *c, uint16_t port) {
    TrojanAudio *a = (TrojanAudio *)c->user;
    if ((port & 0xFFu) == 0x00u) {
        return a->sound_latch2;
    }
    return 0xFFu;
}

static void adp_port_write(Z80CPU *c, uint16_t port, uint8_t val) {
    TrojanAudio *a = (TrojanAudio *)c->user;
    if ((port & 0xFFu) == 0x01u) {
        uint8_t s1 = (uint8_t)((val >> 6) & 1u);
        uint8_t rst = (uint8_t)((val >> 7) & 1u);
        msm5205_playmode_w(&a->msm, (uint8_t)(4u | s1));
        msm5205_reset_w(&a->msm, rst);
        msm5205_data_w(&a->msm, (uint8_t)(val & 0x0Fu));
        a->msm_writes++;
    }
}

static void adp_attach(TrojanAudio *a) {
    a->adpcm_cpu.user         = a;
    a->adpcm_cpu.hw_read      = NULL;
    a->adpcm_cpu.hw_write     = NULL;
    a->adpcm_cpu.port_read    = adp_port_read;
    a->adpcm_cpu.port_write   = adp_port_write;
    a->adpcm_cpu.ram_exec     = NULL;
    a->adpcm_cpu.missing_path = NULL;

    /* ADPCM Z80 has NO RAM on hardware: mark all 256 pages ROM so IRQ rt_push16 is ignored. */
    memset(a->adpcm_cpu.page_flags, Z80_PAGE_ROM, sizeof(a->adpcm_cpu.page_flags));
}

int trojan_audio_load_roms(TrojanAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "tb_02.15h", a->snd_rom, sizeof(a->snd_rom))) {
        return 0;
    }
    if (!load_exact(rom_dir, "tb_01.6d", a->adp_rom, sizeof(a->adp_rom))) {
        return 0;
    }
    ym2203_init_tables();
    msm5205_init_tables();
    a->enabled = 1;
    a->muted = 0;
    a->speed_ratio = 1.0;
    a->drc_ratio = 1.0;
    trojan_audio_reset(a);
    return 1;
}

void trojan_audio_reset(TrojanAudio *a) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->snd_rom, sizeof(a->snd_rom));
    z80_reset(&a->snd_cpu);
    a->snd_cpu.im = 1u;
    a->snd_cpu.irq_vec = 0x0038u;
    snd_attach(a);

    memset(&a->adpcm_cpu, 0, sizeof(a->adpcm_cpu));
    memset(a->adpcm_cpu.mem, 0xFF, sizeof(a->adpcm_cpu.mem));
    memcpy(a->adpcm_cpu.mem, a->adp_rom, sizeof(a->adp_rom));
    z80_reset(&a->adpcm_cpu);
    a->adpcm_cpu.im = 1u;
    a->adpcm_cpu.irq_vec = 0x0038u;
    adp_attach(a);

    ym2203_reset(&a->ym[0]);
    ym2203_reset(&a->ym[1]);

    msm5205_reset(&a->msm);
    msm5205_playmode_w(&a->msm, 4u); /* 4-bit, S1=0 (prescaler 96 -> 4 kHz) */
    msm5205_reset_w(&a->msm, 1u);    /* Hold in reset until tb_01.6d releases */

    a->sound_latch = 0x00u;
    a->sound_latch2 = 0x00u;
    a->reset_asserted = 0u;
    a->last_main_cycles = 0u;
    a->next_sample_cyc = TROJAN_MAIN_PER_SAMPLE;
    a->next_vck_cyc = (double)msm5205_prescaler(&a->msm) * TROJAN_CYC_PER_MSM_CLK;
    a->hp_prev_x = 0.0f;
    a->hp_prev_y = 0.0f;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    a->snd_irqs = 0u;
    a->snd_missing = 0u;
    a->adpcm_irqs = 0u;
    a->adpcm_missing = 0u;
    a->msm_writes = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;
    trojan_audio_clear_buffers_ctx(a);
}

static void run_snd_to(TrojanAudio *a, uint64_t target_cyc) {
    if (a->reset_asserted) {
        a->snd_cpu.cycles = target_cyc;
        return;
    }
    if (!a->snd_cpu.missing_hit && a->snd_cpu.cycles < target_cyc) {
        trojan_sound_z80_run(&a->snd_cpu, target_cyc);
        if (a->snd_cpu.missing_hit) {
            a->snd_missing++;
            fprintf(stderr, "[WARN] Trojan sound Z80 missing PC=0x%04X from 0x%04X\n",
                    a->snd_cpu.missing_pc, a->snd_cpu.missing_from);
        }
    }
    if (a->snd_cpu.cycles < target_cyc) {
        a->snd_cpu.cycles = target_cyc;
    }
}

static void run_adpcm_to(TrojanAudio *a, uint64_t target_cyc) {
    if (!a->adpcm_cpu.missing_hit && a->adpcm_cpu.cycles < target_cyc) {
        trojan_adpcm_z80_run(&a->adpcm_cpu, target_cyc);
        if (a->adpcm_cpu.missing_hit) {
            a->adpcm_missing++;
            fprintf(stderr, "[WARN] Trojan ADPCM Z80 missing PC=0x%04X from 0x%04X\n",
                    a->adpcm_cpu.missing_pc, a->adpcm_cpu.missing_from);
        }
    }
    if (a->adpcm_cpu.cycles < target_cyc) {
        a->adpcm_cpu.cycles = target_cyc;
    }
}

static void advance_adpcm_with_vck(TrojanAudio *a, uint64_t target_cyc) {
    while (a->next_vck_cyc <= (double)target_cyc) {
        uint64_t tick_cyc = (uint64_t)a->next_vck_cyc;
        run_adpcm_to(a, tick_cyc);
        msm5205_step_adpcm(&a->msm);
        a->adpcm_cpu.irq_vec = 0x0038u;
        a->adpcm_cpu.irq_pending = 1u;
        a->adpcm_irqs++;
        int pre = msm5205_prescaler(&a->msm);
        if (pre <= 0) {
            pre = 96;
        }
        a->next_vck_cyc += (double)pre * TROJAN_CYC_PER_MSM_CLK;
    }
    run_adpcm_to(a, target_cyc);
}

void trojan_audio_catchup_ctx(TrojanAudio *a, uint64_t main_cycles) {
    if (!a || !a->enabled) {
        return;
    }
    if (main_cycles <= a->last_main_cycles) {
        return;
    }
    a->last_main_cycles = main_cycles;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double main_per_samp = TROJAN_MAIN_PER_SAMPLE * spd * ratio;
    double eff_out_rate = (double)TROJAN_AUDIO_RATE / ratio;

    while (a->next_sample_cyc <= (double)main_cycles) {
        uint64_t target_cyc = (uint64_t)a->next_sample_cyc;
        run_snd_to(a, target_cyc);
        advance_adpcm_with_vck(a, target_cyc);

        float sample = msm5205_output(&a->msm) * 0.45f;
        if (!a->reset_asserted) {
            sample += ym2203_render_sample(&a->ym[0], TROJAN_YM_CLOCK_HZ, eff_out_rate);
            sample += ym2203_render_sample(&a->ym[1], TROJAN_YM_CLOCK_HZ, eff_out_rate);
        }
        emit_sample(a, sample);

        a->next_sample_cyc += main_per_samp;
    }

    run_snd_to(a, main_cycles);
    advance_adpcm_with_vck(a, main_cycles);
}

void trojan_audio_latch_w(TrojanAudio *a, uint64_t main_cycles, uint8_t val) {
    if (!a) return;
    trojan_audio_catchup_ctx(a, main_cycles);
    a->sound_latch = val;
}

void trojan_audio_latch2_w(TrojanAudio *a, uint64_t main_cycles, uint8_t val) {
    if (!a) return;
    trojan_audio_catchup_ctx(a, main_cycles);
    a->sound_latch2 = val;
}

void trojan_audio_trigger_sound_irq(TrojanAudio *a, uint64_t main_cycles) {
    if (!a) return;
    trojan_audio_catchup_ctx(a, main_cycles);
    if (!a->reset_asserted) {
        a->snd_cpu.irq_vec = 0x0038u;
        a->snd_cpu.irq_pending = 1u;
        a->snd_irqs++;
    }
}

void trojan_audio_reset_line(TrojanAudio *a, uint64_t main_cycles, int asserted) {
    if (!a) return;
    trojan_audio_catchup_ctx(a, main_cycles);
    uint8_t new_rst = asserted ? 1u : 0u;
    if (new_rst && !a->reset_asserted) {
        uint64_t cur_cyc = a->snd_cpu.cycles;
        z80_reset(&a->snd_cpu);
        a->snd_cpu.cycles = cur_cyc;
        a->snd_cpu.im = 1u;
        a->snd_cpu.irq_vec = 0x0038u;
        a->snd_cpu.missing_hit = 0u;
        a->snd_cpu.stop = 0u;
        ym2203_reset(&a->ym[0]);
        ym2203_reset(&a->ym[1]);
    }
    a->reset_asserted = new_rst;
}

void trojan_audio_save(const TrojanAudio *a, TrojanAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->snd_af = a->snd_cpu.af; out->snd_bc = a->snd_cpu.bc;
    out->snd_de = a->snd_cpu.de; out->snd_hl = a->snd_cpu.hl;
    out->snd_af2 = a->snd_cpu.af2; out->snd_bc2 = a->snd_cpu.bc2;
    out->snd_de2 = a->snd_cpu.de2; out->snd_hl2 = a->snd_cpu.hl2;
    out->snd_ix = a->snd_cpu.ix; out->snd_iy = a->snd_cpu.iy;
    out->snd_sp = a->snd_cpu.sp; out->snd_pc = a->snd_cpu.pc;
    out->snd_i = a->snd_cpu.i; out->snd_r = a->snd_cpu.r;
    out->snd_iff1 = a->snd_cpu.iff1; out->snd_iff2 = a->snd_cpu.iff2;
    out->snd_im = a->snd_cpu.im; out->snd_halted = a->snd_cpu.halted;
    out->snd_irq_pending = a->snd_cpu.irq_pending; out->snd_ei_delay = a->snd_cpu.ei_delay;
    out->snd_cycles = a->snd_cpu.cycles;
    memcpy(out->snd_ram, &a->snd_cpu.mem[0xC000], sizeof(out->snd_ram));
    out->ym[0] = a->ym[0];
    out->ym[1] = a->ym[1];

    out->adp_af = a->adpcm_cpu.af; out->adp_bc = a->adpcm_cpu.bc;
    out->adp_de = a->adpcm_cpu.de; out->adp_hl = a->adpcm_cpu.hl;
    out->adp_af2 = a->adpcm_cpu.af2; out->adp_bc2 = a->adpcm_cpu.bc2;
    out->adp_de2 = a->adpcm_cpu.de2; out->adp_hl2 = a->adpcm_cpu.hl2;
    out->adp_ix = a->adpcm_cpu.ix; out->adp_iy = a->adpcm_cpu.iy;
    out->adp_sp = a->adpcm_cpu.sp; out->adp_pc = a->adpcm_cpu.pc;
    out->adp_i = a->adpcm_cpu.i; out->adp_r = a->adpcm_cpu.r;
    out->adp_iff1 = a->adpcm_cpu.iff1; out->adp_iff2 = a->adpcm_cpu.iff2;
    out->adp_im = a->adpcm_cpu.im; out->adp_halted = a->adpcm_cpu.halted;
    out->adp_irq_pending = a->adpcm_cpu.irq_pending; out->adp_ei_delay = a->adpcm_cpu.ei_delay;
    out->adp_cycles = a->adpcm_cpu.cycles;
    out->msm = a->msm;

    out->sound_latch = a->sound_latch;
    out->sound_latch2 = a->sound_latch2;
    out->reset_asserted = a->reset_asserted;
    out->last_main_cycles = a->last_main_cycles;
    out->next_sample_cyc = a->next_sample_cyc;
    out->next_vck_cyc = a->next_vck_cyc;
    out->hp_prev_x = a->hp_prev_x;
    out->hp_prev_y = a->hp_prev_y;
}

void trojan_audio_restore(TrojanAudio *a, const TrojanAudioSave *in) {
    memset(&a->snd_cpu, 0, sizeof(a->snd_cpu));
    memcpy(a->snd_cpu.mem, a->snd_rom, sizeof(a->snd_rom));
    memcpy(&a->snd_cpu.mem[0xC000], in->snd_ram, sizeof(in->snd_ram));
    a->snd_cpu.af = in->snd_af; a->snd_cpu.bc = in->snd_bc;
    a->snd_cpu.de = in->snd_de; a->snd_cpu.hl = in->snd_hl;
    a->snd_cpu.af2 = in->snd_af2; a->snd_cpu.bc2 = in->snd_bc2;
    a->snd_cpu.de2 = in->snd_de2; a->snd_cpu.hl2 = in->snd_hl2;
    a->snd_cpu.ix = in->snd_ix; a->snd_cpu.iy = in->snd_iy;
    a->snd_cpu.sp = in->snd_sp; a->snd_cpu.pc = in->snd_pc;
    a->snd_cpu.i = in->snd_i; a->snd_cpu.r = in->snd_r;
    a->snd_cpu.iff1 = in->snd_iff1; a->snd_cpu.iff2 = in->snd_iff2;
    a->snd_cpu.im = in->snd_im; a->snd_cpu.halted = in->snd_halted;
    a->snd_cpu.irq_pending = in->snd_irq_pending; a->snd_cpu.ei_delay = in->snd_ei_delay;
    a->snd_cpu.irq_vec = 0x0038u;
    a->snd_cpu.cycles = in->snd_cycles;
    snd_attach(a);

    a->ym[0] = in->ym[0];
    a->ym[1] = in->ym[1];

    memset(&a->adpcm_cpu, 0, sizeof(a->adpcm_cpu));
    memset(a->adpcm_cpu.mem, 0xFF, sizeof(a->adpcm_cpu.mem));
    memcpy(a->adpcm_cpu.mem, a->adp_rom, sizeof(a->adp_rom));
    a->adpcm_cpu.af = in->adp_af; a->adpcm_cpu.bc = in->adp_bc;
    a->adpcm_cpu.de = in->adp_de; a->adpcm_cpu.hl = in->adp_hl;
    a->adpcm_cpu.af2 = in->adp_af2; a->adpcm_cpu.bc2 = in->adp_bc2;
    a->adpcm_cpu.de2 = in->adp_de2; a->adpcm_cpu.hl2 = in->adp_hl2;
    a->adpcm_cpu.ix = in->adp_ix; a->adpcm_cpu.iy = in->adp_iy;
    a->adpcm_cpu.sp = in->adp_sp; a->adpcm_cpu.pc = in->adp_pc;
    a->adpcm_cpu.i = in->adp_i; a->adpcm_cpu.r = in->adp_r;
    a->adpcm_cpu.iff1 = in->adp_iff1; a->adpcm_cpu.iff2 = in->adp_iff2;
    a->adpcm_cpu.im = in->adp_im; a->adpcm_cpu.halted = in->adp_halted;
    a->adpcm_cpu.irq_pending = in->adp_irq_pending; a->adpcm_cpu.ei_delay = in->adp_ei_delay;
    a->adpcm_cpu.irq_vec = 0x0038u;
    a->adpcm_cpu.cycles = in->adp_cycles;
    adp_attach(a);

    a->msm = in->msm;
    a->sound_latch = in->sound_latch;
    a->sound_latch2 = in->sound_latch2;
    a->reset_asserted = in->reset_asserted;
    a->last_main_cycles = in->last_main_cycles;
    a->next_sample_cyc = in->next_sample_cyc;
    a->next_vck_cyc = in->next_vck_cyc;
    a->hp_prev_x = in->hp_prev_x;
    a->hp_prev_y = in->hp_prev_y;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    trojan_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int trojan_audio_open_waveout(TrojanAudio *a) {
    if (a->waveout_open) return 1;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = TROJAN_AUDIO_RATE;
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
    for (int i = 0; i < TROJAN_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(TROJAN_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void trojan_audio_close_waveout(TrojanAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < TROJAN_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void trojan_audio_clear_buffers_ctx(TrojanAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < TROJAN_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void trojan_audio_submit_ctx(TrojanAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < TROJAN_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % TROJAN_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > TROJAN_WAVEOUT_SAMPLES) ? TROJAN_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % TROJAN_WAVEOUT_BUFS;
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
int  trojan_audio_open_waveout(TrojanAudio *a) { (void)a; return 0; }
void trojan_audio_close_waveout(TrojanAudio *a) { (void)a; }
void trojan_audio_clear_buffers_ctx(TrojanAudio *a) { a->pcm_count = 0; }
void trojan_audio_submit_ctx(TrojanAudio *a) { a->pcm_count = 0; }
#endif

int  trojan_audio_open(void)               { return g_audio_ctx ? trojan_audio_open_waveout(g_audio_ctx) : 0; }
void trojan_audio_close(void)              { if (g_audio_ctx) trojan_audio_close_waveout(g_audio_ctx); }
void trojan_audio_set_muted(int muted)     { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  trojan_audio_is_muted(void)           { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void trojan_audio_clear_buffers(void)      { if (g_audio_ctx) trojan_audio_clear_buffers_ctx(g_audio_ctx); }
void trojan_audio_catchup(uint64_t cyc)    { if (g_audio_ctx) trojan_audio_catchup_ctx(g_audio_ctx, cyc); }
void trojan_audio_submit(void)             { if (g_audio_ctx) trojan_audio_submit_ctx(g_audio_ctx); }
void trojan_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

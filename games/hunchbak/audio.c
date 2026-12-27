#include "audio.h"
#include "hw.h"
#include "s2650_sound_gen.h"
#include "s2650_sub_gen.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#endif

/* Clean-room Century CVS audio + speech subsystem (BSD-3-Clause).
 * Reference specification: MAME src/mame/misc/cvs.cpp.
 *
 * Clocks:
 *   audiocpu  (S2650):   14.318181 MHz / 16 = 894,886.3125 Hz (1:2 of maincpu)
 *   speechcpu (S2650):   14.318181 MHz / 16 = 894,886.3125 Hz (no RAM, no IRQ)
 *   sense_osc:           380 Hz square wave
 *   TMS5100:             620,000 Hz / 80 = 7,750 Hz LPC-10 output
 */

#define CVS_TMS_RATE_HZ      7750.0
#define CVS_SENSE_HALF_HZ    760.0 /* 380 Hz * 2 transitions/sec */
#define CVS_CYC_PER_SAMPLE   (HUNCHBAK_SND_CLOCK_HZ / (double)HUNCHBAK_AUDIO_RATE)

#define CVS_WAVEOUT_BUFS     8
#define CVS_WAVEOUT_SAMPLES  1024

static HunchbakAudio *g_audio_ctx = NULL;

#ifdef _WIN32
static HWAVEOUT g_hwo = NULL;
static WAVEHDR  g_whdr[CVS_WAVEOUT_BUFS];
static int16_t  g_wbuf[CVS_WAVEOUT_BUFS][CVS_WAVEOUT_SAMPLES * 2];
static int      g_wpos = 0;
static int      g_waveout_open = 0;
#endif

void hunchbak_audio_bind(HunchbakAudio *a) {
    g_audio_ctx = a;
}

static int cvs_sense_380hz(S2650CPU *c) {
    uint64_t half_periods = (uint64_t)((double)c->cycles * CVS_SENSE_HALF_HZ / HUNCHBAK_SND_CLOCK_HZ);
    return (int)(half_periods & 1u);
}

/* --- Speech ROM bit reader --- */
static int speech_rom_read_bit(void *ctx) {
    HunchbakAudio *a = (HunchbakAudio *)ctx;
    if (!a->speech_data) {
        return 0;
    }
    const uint16_t mask = (uint16_t)(0x0800u * 8u - 1u);
    a->speech_rom_bit_addr &= mask;
    int bit = (a->speech_data[a->speech_rom_bit_addr >> 3] >> (a->speech_rom_bit_addr & 7u)) & 1;
    a->speech_rom_bit_addr = (uint16_t)((a->speech_rom_bit_addr + 1u) & mask);
    return bit;
}

/* --- Audio S2650 bus --- */
static uint8_t aud_hw_read(S2650CPU *c, uint16_t addr) {
    HunchbakAudio *a = (HunchbakAudio *)c->hw_ctx;
    if (addr < 0x1000u) return c->mem[addr];
    if (addr >= 0x1000u && addr <= 0x107Fu) return c->mem[addr];
    if (addr == 0x1800u) return a->audio_command;
    return 0xFFu;
}

static void aud_hw_write(S2650CPU *c, uint16_t addr, uint8_t val) {
    HunchbakAudio *a = (HunchbakAudio *)c->hw_ctx;
    if (addr >= 0x1000u && addr <= 0x107Fu) {
        c->mem[addr] = val;
        return;
    }
    if (addr == 0x1840u) {
        a->dac8 = val;
        a->dac8_writes++;
        return;
    }
    if (addr >= 0x1880u && addr <= 0x1883u) {
        a->dac4_bits[addr - 0x1880u] = (uint8_t)((val >> 7) & 1u);
        a->dac4_writes++;
        return;
    }
    if (addr >= 0x1884u && addr <= 0x1887u) {
        a->sh_trig[addr - 0x1884u] = (uint8_t)(val & 1u);
        a->trig_writes++;
        return;
    }
}

static uint8_t aud_intack(S2650CPU *c) {
    HunchbakAudio *a = (HunchbakAudio *)c->hw_ctx;
    c->irq_line = 0u;
    a->audio_irqs++;
    return 0x03u;
}

/* --- Speech S2650 bus --- */
static uint8_t sp_hw_read(S2650CPU *c, uint16_t addr) {
    HunchbakAudio *a = (HunchbakAudio *)c->hw_ctx;
    if (addr < 0x0800u) return c->mem[addr];
    if (addr == 0x1D80u) {
        return (uint8_t)(((tms5100_ctl_r(&a->tms) ^ 1u) << 7) | (a->audio_command & 0x7Fu));
    }
    return 0xFFu;
}

static void sp_hw_write(S2650CPU *c, uint16_t addr, uint8_t val) {
    HunchbakAudio *a = (HunchbakAudio *)c->hw_ctx;
    if (addr == 0x1D00u) {
        a->speech_rom_bit_addr = (uint16_t)((a->speech_rom_bit_addr & 0xF800u) | ((uint16_t)val << 3));
        return;
    }
    if (addr == 0x1D40u) {
        a->speech_rom_bit_addr = (uint16_t)((a->speech_rom_bit_addr & 0x07FFu) | ((uint16_t)val << 11));
        return;
    }
    if (addr >= 0x1DDCu && addr <= 0x1DDEu) {
        a->tms_ctl_bits[addr - 0x1DDCu] = (uint8_t)((~val >> 7) & 1u);
        uint8_t ctl = (uint8_t)((a->tms_ctl_bits[1] << 1) |
                                (a->tms_ctl_bits[2] << 2) |
                                (a->tms_ctl_bits[1] << 3));
        tms5100_ctl_w(&a->tms, ctl);
        a->speech_cmds++;
        return;
    }
    if (addr == 0x1DDFu) {
        tms5100_pdc_w(&a->tms, (int)((~val >> 7) & 1u));
        a->speech_cmds++;
        return;
    }
}

static void attach_audio_buses(HunchbakAudio *a, const uint8_t *audio_rom,
                               const uint8_t *speech_rom, const uint8_t *speech_data) {
    if (audio_rom) {
        memcpy(a->audio_cpu.mem, audio_rom, 0x1000u);
    }
    s2650_map_pages(&a->audio_cpu, 0x00u, 0x7Fu, S2650_PAGE_HW, S2650_PAGE_HW);
    s2650_map_pages(&a->audio_cpu, 0x00u, 0x0Fu, S2650_PAGE_ROM, S2650_PAGE_HW);
    a->audio_cpu.hw_read      = aud_hw_read;
    a->audio_cpu.hw_write     = aud_hw_write;
    a->audio_cpu.io_read      = NULL;
    a->audio_cpu.io_write     = NULL;
    a->audio_cpu.data_read    = NULL;
    a->audio_cpu.data_write   = NULL;
    a->audio_cpu.sense_read   = cvs_sense_380hz;
    a->audio_cpu.flag_write   = NULL;
    a->audio_cpu.intack       = aud_intack;
    a->audio_cpu.hw_ctx       = a;
    /* Logged explicitly below only for ROM misses (< 0x1000), never for the 0x1000 RAM trampoline */
    a->audio_cpu.missing_path = NULL;

    if (speech_rom) {
        memcpy(a->speech_cpu.mem, speech_rom, 0x0800u);
    }
    s2650_map_pages(&a->speech_cpu, 0x00u, 0x7Fu, S2650_PAGE_HW, S2650_PAGE_HW);
    s2650_map_pages(&a->speech_cpu, 0x00u, 0x07u, S2650_PAGE_ROM, S2650_PAGE_HW);
    a->speech_cpu.hw_read      = sp_hw_read;
    a->speech_cpu.hw_write     = sp_hw_write;
    a->speech_cpu.io_read      = NULL;
    a->speech_cpu.io_write     = NULL;
    a->speech_cpu.data_read    = NULL;
    a->speech_cpu.data_write   = NULL;
    a->speech_cpu.sense_read   = cvs_sense_380hz;
    a->speech_cpu.flag_write   = NULL;
    a->speech_cpu.intack       = NULL;
    a->speech_cpu.hw_ctx       = a;
    a->speech_cpu.missing_path = "faltantes_hunchbak_sub.txt";

    a->speech_data = speech_data;
    a->tms.read_bit = speech_rom_read_bit;
    a->tms.read_ctx = a;
}

void hunchbak_audio_reset(HunchbakAudio *a, const uint8_t *audio_rom,
                          const uint8_t *speech_rom, const uint8_t *speech_data) {
    memset(a, 0, sizeof(*a));
    a->speed_ratio = 1.0;
    a->drc_ratio = 1.0;
    tms5100_init(&a->tms, speech_rom_read_bit, a);
    attach_audio_buses(a, audio_rom, speech_rom, speech_data);
    s2650_reset(&a->audio_cpu);
    s2650_reset(&a->speech_cpu);
    a->audio_cpu.stop = 0;
    a->speech_cpu.stop = 0;
}

static void emit_sample(HunchbakAudio *a, float raw) {
    /* Gentle 1-pole analog LPF to tame DAC/beeper stepping before DC blocker */
    a->lp_state += 0.55f * (raw - a->lp_state);
    float flt = a->lp_state;
    float y = flt - a->hp_prev_x + 0.996f * a->hp_prev_y;
    a->hp_prev_x = flt;
    a->hp_prev_y = y;

    float scaled = y * 24000.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < HUNCHBAK_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

static float step_beeper(HunchbakAudio *a, int idx, double freq_hz, int enabled, double eff_rate) {
    if (!enabled || freq_hz <= 0.0) {
        a->beep_out[idx] = 0u;
        return 0.0f;
    }
    a->beep_phase[idx] += freq_hz / eff_rate;
    if (a->beep_phase[idx] >= 0.5) {
        a->beep_phase[idx] -= 0.5;
        a->beep_out[idx] ^= 1u;
    }
    return a->beep_out[idx] ? 1.0f : -1.0f;
}

static void step_audio_to(HunchbakAudio *a, uint64_t main_cycles) {
    if (main_cycles <= a->last_main_cyc) {
        return;
    }
    a->last_main_cyc = main_cycles;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = CVS_CYC_PER_SAMPLE * spd * ratio;
    double eff_rate = (double)HUNCHBAK_AUDIO_RATE / (spd * ratio);
    double target_snd = (double)main_cycles * 0.5; /* audio/speech S2650 run at 1/2 main clock */

    while (a->snd_sample_pos + cyc_per_samp <= target_snd) {
        a->snd_sample_pos += cyc_per_samp;
        uint64_t step_t = (uint64_t)a->snd_sample_pos;

        /* Advance audio S2650 tightly locked to step_t (handles 0x1000..0x1004 RAM trampoline inline) */
        while (!a->audio_cpu.stop && a->audio_cpu.cycles < step_t) {
            if (a->audio_cpu.pc >= 0x1000u && a->audio_cpu.pc <= 0x107Fu) {
                uint16_t pc = a->audio_cpu.pc;
                uint8_t op = a->audio_cpu.mem[pc];
                if (op == 0x75u) { /* CPSL imm */
                    s2650_cpsl(&a->audio_cpu, a->audio_cpu.mem[(pc + 1u) & 0x7FFFu]);
                    a->audio_cpu.pc = (uint16_t)(pc + 2u);
                    a->audio_cpu.cycles += 9u;
                } else if (op == 0x77u) { /* PPSL imm */
                    s2650_ppsl(&a->audio_cpu, a->audio_cpu.mem[(pc + 1u) & 0x7FFFu]);
                    a->audio_cpu.pc = (uint16_t)(pc + 2u);
                    a->audio_cpu.cycles += 9u;
                } else if (op == 0x37u) { /* RETE,un */
                    a->audio_cpu.cycles += 9u;
                    a->audio_cpu.last_pc = pc;
                    a->audio_cpu.pc = s2650_pop_ras(&a->audio_cpu);
                    s2650_set_psu(&a->audio_cpu, (uint8_t)(a->audio_cpu.psu & ~S2650_PSU_II));
                } else {
                    break;
                }
                continue;
            }
            hunchbak_sound_s2650_run(&a->audio_cpu, step_t);
            if (a->audio_cpu.stop && a->audio_cpu.missing_hit) {
                if (a->audio_cpu.missing_pc >= 0x1000u && a->audio_cpu.missing_pc <= 0x1004u &&
                    a->audio_cpu.mem[a->audio_cpu.missing_pc] == 0x75u) {
                    a->audio_cpu.stop = 0;
                    a->audio_cpu.missing_hit = 0;
                    a->audio_cpu.missing_pc = 0u;
                    a->audio_cpu.missing_from = 0u;
                    continue;
                } else {
                    FILE *fp = fopen("faltantes_hunchbak_snd.txt", "a");
                    if (fp) {
                        fprintf(fp, "0x%04X  # from 0x%04X\n",
                                (unsigned)a->audio_cpu.missing_pc,
                                (unsigned)a->audio_cpu.missing_from);
                        fclose(fp);
                    }
                    break;
                }
            }
        }
        if (!a->speech_cpu.stop && a->speech_cpu.cycles < step_t) {
            hunchbak_sub_s2650_run(&a->speech_cpu, step_t);
        }

        a->tms_accum += CVS_TMS_RATE_HZ;
        while (a->tms_accum >= eff_rate) {
            a->tms_accum -= eff_rate;
            a->last_tms_sample = tms5100_step_sample(&a->tms);
        }

        float dac8_f = ((float)a->dac8 - 128.0f) * (1.0f / 128.0f);
        int dac4_val = (int)a->dac4_bits[0] |
                       ((int)a->dac4_bits[1] << 1) |
                       ((int)a->dac4_bits[2] << 2) |
                       ((int)a->dac4_bits[3] << 3);
        float dac4_f = ((float)dac4_val - 7.5f) * (1.0f / 7.5f);

        /* MAME sh_trigger_w mapping:
         *   trig[0] -> beep[2] (8038 @ dac8*4 Hz)
         *   trig[1] -> beep[2] gain (0.5 if set, 1.0 if clear)
         *   trig[2] -> beep[0] (600 Hz)
         *   trig[3] -> beep[1] (150 Hz)
         */
        float b0 = step_beeper(a, 0, 600.0, a->sh_trig[2], eff_rate);
        float b1 = step_beeper(a, 1, 150.0, a->sh_trig[3], eff_rate);
        float b2 = step_beeper(a, 2, (double)a->dac8 * 4.0, a->sh_trig[0], eff_rate);
        float b2_gain = a->sh_trig[1] ? 0.0375f : 0.075f;
        float tms_f = (float)a->last_tms_sample * (1.0f / 32768.0f);

        float mix = dac8_f * 0.20f + dac4_f * 0.25f +
                    b0 * 0.15f + b1 * 0.15f + b2 * b2_gain +
                    tms_f * 0.45f;
        emit_sample(a, mix);
    }
}

void hunchbak_audio_command_w(uint64_t main_cycles, uint8_t data) {
    if (!g_audio_ctx) {
        return;
    }
    HunchbakAudio *a = g_audio_ctx;
    if (data == a->audio_command) {
        return;
    }
    step_audio_to(a, main_cycles);
    if ((~a->audio_command & data & 0x80u) != 0u) {
        a->audio_cpu.irq_line = 1u;
    }
    a->audio_command = data;
}

void hunchbak_audio_catchup(uint64_t main_cycles) {
    if (!g_audio_ctx) {
        return;
    }
    step_audio_to(g_audio_ctx, main_cycles);
}

/* --- Save-state serialization --- */
typedef struct {
    uint8_t  aud_r[7], aud_psu, aud_psl, aud_halted, aud_irq;
    uint16_t aud_ras[8], aud_pc;
    uint64_t aud_cyc;
    uint8_t  aud_ram[0x80];

    uint8_t  sp_r[7], sp_psu, sp_psl, sp_halted, sp_irq;
    uint16_t sp_ras[8], sp_pc;
    uint64_t sp_cyc;

    TMS5100  tms;

    uint8_t  audio_command, dac8, dac4_bits[4], sh_trig[4], tms_ctl_bits[3];
    uint16_t speech_rom_bit_addr;
    double   beep_phase[3];
    uint8_t  beep_out[3];
    uint64_t last_main_cyc;
    double   snd_sample_pos, tms_accum;
    int16_t  last_tms_sample;
    float    lp_state, hp_prev_x, hp_prev_y;
} HunchbakAudioBlob;

size_t hunchbak_audio_state_size(void) {
    return sizeof(HunchbakAudioBlob);
}

int hunchbak_audio_save_state(const HunchbakAudio *a, void *dst, size_t cap) {
    if (cap < sizeof(HunchbakAudioBlob)) {
        return 0;
    }
    HunchbakAudioBlob b;
    memset(&b, 0, sizeof(b));
    memcpy(b.aud_r, a->audio_cpu.r, sizeof(b.aud_r));
    memcpy(b.aud_ras, a->audio_cpu.ras, sizeof(b.aud_ras));
    b.aud_pc     = a->audio_cpu.pc;
    b.aud_psu    = a->audio_cpu.psu;
    b.aud_psl    = a->audio_cpu.psl;
    b.aud_halted = a->audio_cpu.halted;
    b.aud_irq    = a->audio_cpu.irq_line;
    b.aud_cyc    = a->audio_cpu.cycles;
    memcpy(b.aud_ram, a->audio_cpu.mem + 0x1000u, sizeof(b.aud_ram));

    memcpy(b.sp_r, a->speech_cpu.r, sizeof(b.sp_r));
    memcpy(b.sp_ras, a->speech_cpu.ras, sizeof(b.sp_ras));
    b.sp_pc     = a->speech_cpu.pc;
    b.sp_psu    = a->speech_cpu.psu;
    b.sp_psl    = a->speech_cpu.psl;
    b.sp_halted = a->speech_cpu.halted;
    b.sp_irq    = a->speech_cpu.irq_line;
    b.sp_cyc    = a->speech_cpu.cycles;

    b.tms = a->tms;
    b.tms.read_bit = NULL;
    b.tms.read_ctx = NULL;

    b.audio_command = a->audio_command;
    b.dac8 = a->dac8;
    memcpy(b.dac4_bits, a->dac4_bits, sizeof(b.dac4_bits));
    memcpy(b.sh_trig, a->sh_trig, sizeof(b.sh_trig));
    memcpy(b.tms_ctl_bits, a->tms_ctl_bits, sizeof(b.tms_ctl_bits));
    b.speech_rom_bit_addr = a->speech_rom_bit_addr;
    memcpy(b.beep_phase, a->beep_phase, sizeof(b.beep_phase));
    memcpy(b.beep_out, a->beep_out, sizeof(b.beep_out));
    b.last_main_cyc   = a->last_main_cyc;
    b.snd_sample_pos  = a->snd_sample_pos;
    b.tms_accum       = a->tms_accum;
    b.last_tms_sample = a->last_tms_sample;
    b.lp_state        = a->lp_state;
    b.hp_prev_x       = a->hp_prev_x;
    b.hp_prev_y       = a->hp_prev_y;

    memcpy(dst, &b, sizeof(b));
    return 1;
}

int hunchbak_audio_load_state(HunchbakAudio *a, const uint8_t *audio_rom,
                              const uint8_t *speech_rom, const uint8_t *speech_data,
                              const void *src, size_t size) {
    if (size < sizeof(HunchbakAudioBlob)) {
        return 0;
    }
    HunchbakAudioBlob b;
    memcpy(&b, src, sizeof(b));

    memcpy(a->audio_cpu.r, b.aud_r, sizeof(b.aud_r));
    memcpy(a->audio_cpu.ras, b.aud_ras, sizeof(b.aud_ras));
    a->audio_cpu.pc     = b.aud_pc;
    a->audio_cpu.psu    = b.aud_psu;
    a->audio_cpu.psl    = b.aud_psl;
    a->audio_cpu.halted = b.aud_halted;
    a->audio_cpu.irq_line = b.aud_irq;
    a->audio_cpu.cycles = b.aud_cyc;
    a->audio_cpu.stop   = 0;
    a->audio_cpu.missing_hit = 0;
    memcpy(a->audio_cpu.mem + 0x1000u, b.aud_ram, sizeof(b.aud_ram));

    memcpy(a->speech_cpu.r, b.sp_r, sizeof(b.sp_r));
    memcpy(a->speech_cpu.ras, b.sp_ras, sizeof(b.sp_ras));
    a->speech_cpu.pc     = b.sp_pc;
    a->speech_cpu.psu    = b.sp_psu;
    a->speech_cpu.psl    = b.sp_psl;
    a->speech_cpu.halted = b.sp_halted;
    a->speech_cpu.irq_line = b.sp_irq;
    a->speech_cpu.cycles = b.sp_cyc;
    a->speech_cpu.stop   = 0;
    a->speech_cpu.missing_hit = 0;

    a->tms = b.tms;
    a->audio_command = b.audio_command;
    a->dac8 = b.dac8;
    memcpy(a->dac4_bits, b.dac4_bits, sizeof(b.dac4_bits));
    memcpy(a->sh_trig, b.sh_trig, sizeof(b.sh_trig));
    memcpy(a->tms_ctl_bits, b.tms_ctl_bits, sizeof(b.tms_ctl_bits));
    a->speech_rom_bit_addr = b.speech_rom_bit_addr;
    memcpy(a->beep_phase, b.beep_phase, sizeof(b.beep_phase));
    memcpy(a->beep_out, b.beep_out, sizeof(b.beep_out));
    a->last_main_cyc   = b.last_main_cyc;
    a->snd_sample_pos  = b.snd_sample_pos;
    a->tms_accum       = b.tms_accum;
    a->last_tms_sample = b.last_tms_sample;
    a->lp_state        = b.lp_state;
    a->hp_prev_x       = b.hp_prev_x;
    a->hp_prev_y       = b.hp_prev_y;
    a->pcm_count       = 0;
    a->drc_ratio       = 1.0;

    attach_audio_buses(a, audio_rom, speech_rom, speech_data);
    hunchbak_audio_clear_buffers();
    return 1;
}

#ifdef _WIN32
int hunchbak_audio_open(void) {
    if (g_waveout_open) return 1;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = HUNCHBAK_AUDIO_RATE;
    wfx.wBitsPerSample  = 16;
    wfx.nBlockAlign     = (WORD)(wfx.nChannels * (wfx.wBitsPerSample / 8));
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

    MMRESULT res = waveOutOpen(&g_hwo, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL);
    if (res != MMSYSERR_NOERROR) {
        fprintf(stderr, "[WARN] Could not open waveOut (err=%u); running without audio.\n", (unsigned)res);
        return 0;
    }
    memset(g_whdr, 0, sizeof(g_whdr));
    memset(g_wbuf, 0, sizeof(g_wbuf));
    for (int i = 0; i < CVS_WAVEOUT_BUFS; i++) {
        g_whdr[i].lpData         = (LPSTR)g_wbuf[i];
        g_whdr[i].dwBufferLength = (DWORD)(CVS_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(g_hwo, &g_whdr[i], sizeof(WAVEHDR));
        g_whdr[i].dwFlags |= WHDR_DONE;
    }
    g_wpos = 0;
    g_waveout_open = 1;
    return 1;
}

void hunchbak_audio_close(void) {
    if (!g_waveout_open) return;
    waveOutReset(g_hwo);
    for (int i = 0; i < CVS_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(g_hwo, &g_whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(g_hwo);
    g_hwo = NULL;
    g_waveout_open = 0;
}

void hunchbak_audio_clear_buffers(void) {
    if (g_audio_ctx) {
        g_audio_ctx->pcm_count = 0;
        g_audio_ctx->drc_ratio = 1.0;
    }
    if (g_waveout_open) {
        waveOutReset(g_hwo);
        for (int i = 0; i < CVS_WAVEOUT_BUFS; i++) {
            g_whdr[i].dwFlags |= WHDR_DONE;
        }
        g_wpos = 0;
    }
}

void hunchbak_audio_submit(void) {
    if (!g_audio_ctx || !g_waveout_open || g_audio_ctx->muted || g_audio_ctx->pcm_count <= 0) {
        if (g_audio_ctx) g_audio_ctx->pcm_count = 0;
        return;
    }
    HunchbakAudio *a = g_audio_ctx;
    int queued = 0;
    for (int i = 0; i < CVS_WAVEOUT_BUFS; i++) {
        if ((g_whdr[i].dwFlags & WHDR_DONE) == 0) queued++;
    }
    if (queued == 0) {
        const int pre_samples = 740;
        for (int p = 0; p < 2; p++) {
            WAVEHDR *hdr = &g_whdr[g_wpos];
            if ((hdr->dwFlags & WHDR_DONE) == 0) break;
            memset(g_wbuf[g_wpos], 0, (size_t)pre_samples * 2 * sizeof(int16_t));
            hdr->dwBufferLength = (DWORD)((size_t)pre_samples * 2 * sizeof(int16_t));
            hdr->dwFlags &= ~WHDR_DONE;
            waveOutWrite(g_hwo, hdr, sizeof(WAVEHDR));
            g_wpos = (g_wpos + 1) % CVS_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &g_whdr[g_wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > CVS_WAVEOUT_SAMPLES) ? CVS_WAVEOUT_SAMPLES : remain;
        memcpy(g_wbuf[g_wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(g_hwo, hdr, sizeof(WAVEHDR));
        g_wpos = (g_wpos + 1) % CVS_WAVEOUT_BUFS;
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
int  hunchbak_audio_open(void) { return 0; }
void hunchbak_audio_close(void) {}
void hunchbak_audio_clear_buffers(void) { if (g_audio_ctx) g_audio_ctx->pcm_count = 0; }
void hunchbak_audio_submit(void) { if (g_audio_ctx) g_audio_ctx->pcm_count = 0; }
#endif

void hunchbak_audio_set_muted(int muted) {
    if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0;
}

int hunchbak_audio_is_muted(void) {
    return g_audio_ctx ? g_audio_ctx->muted : 1;
}

void hunchbak_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

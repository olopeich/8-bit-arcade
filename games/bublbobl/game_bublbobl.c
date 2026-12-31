#include "game_api.h"
#include "z80_gen.h"
#include "z80_sub_gen.h"
#include "hw.h"
#include "video.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Exact Bubble Bobble screen timing from MAME taito/bublbobl.cpp:
 *   MAIN_XTAL = 24,000,000 Hz
 *   main/sub Z80 = 6,000,000 Hz (384 cyc/scanline, 264 scanlines => 101,376 cyc/frame, 59.185606 Hz)
 *   MC6801U4 MCU = 4,000,000 / 4 = 1,000,000 Hz E-clock (64 cyc/scanline = 384 / 6 exact)
 */
#define BUBLBOBL_SCANLINES        264
#define BUBLBOBL_VBLANK_START     240
#define BUBLBOBL_CYC_PER_LINE     384u
#define BUBLBOBL_MCU_CYC_PER_LINE 64u
#define BUBLBOBL_CYCLES_PER_FRAME (BUBLBOBL_SCANLINES * BUBLBOBL_CYC_PER_LINE)
#define BUBLBOBL_TARGET_HZ        (6000000.0 / (double)BUBLBOBL_CYCLES_PER_FRAME)

#define BUBLBOBL_STATE_MAGIC      0x42424C31u /* "BBL1" */
#define BUBLBOBL_STATE_VERSION    1u

typedef struct {
    uint8_t  vram_objram[0x2000];  /* 0xC000..0xDFFF */
    uint8_t  share1[0x1800];       /* 0xE000..0xF7FF */
    uint8_t  paletteram[0x0200];   /* 0xF800..0xF9FF */
    uint8_t  mcu_sharedram[0x0400];/* 0xFC00..0xFFFF */

    uint16_t sub_af, sub_bc, sub_de, sub_hl;
    uint16_t sub_af2, sub_bc2, sub_de2, sub_hl2;
    uint16_t sub_ix, sub_iy, sub_sp, sub_pc;
    uint8_t  sub_i, sub_r, sub_iff1, sub_iff2, sub_im, sub_halted;
    uint8_t  sub_nmi_pending, sub_irq_pending, sub_ei_delay, sub_pad;
    uint64_t sub_cycles;

    uint8_t  bank_reg, sub_in_reset, video_enable, flip_screen;
    BublboblMCUSave   mcu;
    BublboblAudioSave audio;
} BublboblSaveState;

static BublboblHW    g_hw;
static BublboblVideo g_vid;
static Z80CPU       *g_last_cpu = NULL;
static uint8_t       g_coin_prev = 0u;
static uint8_t       g_coin_pulse = 0u;

static void bublbobl_apply_config(const DkongConfig *cfg) {
    /* DSW0 default: Mode=English(0x04), Flip=Off(0x02), Demo=On(0x08), CoinA=1C/1C(0x30), CoinB=1C/1C(0xC0) = 0xFE */
    uint8_t dsw0 = 0xFEu;
    /* DSW1 default: Difficulty(0..1)=Normal(3), Bonus(2..3)=30K/100K/400K(0x0C), Lives(4..5)=3(0x30),
     *               Unknown(6)=Off(0x40), ROM Type(7)=IC52=512kb(0x80) => 0xFF */
    uint8_t dsw1 = 0xFFu;

    if (cfg) {
        static const uint8_t diff_map[4] = { 0x02u, 0x03u, 0x01u, 0x00u };
        int diff = cfg->difficulty;
        if (diff < 0 || diff > 3) diff = 1;
        dsw1 = (uint8_t)((dsw1 & 0xFCu) | diff_map[diff]);
    }
    g_hw.dsw0 = dsw0;
    g_hw.dsw1 = dsw1;
}

static int bublbobl_load_roms(const char *rom_dir) {
    if (!bublbobl_hw_load_roms(&g_hw, rom_dir)) return 0;
    if (!bublbobl_video_load_roms(&g_vid, rom_dir)) return 0;
    return 1;
}

static void bublbobl_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    g_coin_prev = 0u;
    g_coin_pulse = 0u;
    bublbobl_hw_reset(&g_hw, cpu);
    bublbobl_apply_config(cfg);
    cpu->missing_path = missing_path;
}

static void bublbobl_set_inputs(const GameInputs *in) {
    /* IN0: bit0=tilt(lo), bit1=service(lo), bit2=coin1(HI), bit3=coin2(HI) */
    uint8_t in0 = 0x03u;
    uint8_t in1 = 0xFFu;
    uint8_t in2 = 0xFFu;

    if (in) {
        if (in->coin && !g_coin_prev) {
            g_coin_pulse = 3u;
        }
        g_coin_prev = in->coin ? 1u : 0u;
        if (g_coin_pulse > 0u) {
            in0 |= 0x04u; /* Active-HIGH coin 1 */
            g_coin_pulse--;
        }

        /* IN1 (active low): bit0=L, bit1=R, bit4=Btn2(Jump), bit5=Btn1(Bubble), bit6=Start1 */
        if (in->left)    in1 &= (uint8_t)~0x01u;
        if (in->right)   in1 &= (uint8_t)~0x02u;
        if (in->button2) in1 &= (uint8_t)~0x10u;
        if (in->jump)    in1 &= (uint8_t)~0x20u;
        if (in->start1)  in1 &= (uint8_t)~0x40u;

        /* IN2 (active low): P2 mirror + Start2 */
        if (in->left)    in2 &= (uint8_t)~0x01u;
        if (in->right)   in2 &= (uint8_t)~0x02u;
        if (in->button2) in2 &= (uint8_t)~0x10u;
        if (in->jump)    in2 &= (uint8_t)~0x20u;
        if (in->start2)  in2 &= (uint8_t)~0x40u;
    }

    g_hw.in0 = in0;
    g_hw.mcu.in0 = in0;
    g_hw.in1 = in1;
    g_hw.in2 = in2;
}

static void bublbobl_on_vblank(Z80CPU *cpu) {
    (void)cpu;
    /* All VBlank IRQs are delivered per-scanline inside bublbobl_run_frame */
}

static void bublbobl_run_frame(Z80CPU *main_cpu, uint64_t target_cycles) {
    g_last_cpu = main_cpu;
    uint64_t frame_base = main_cpu->cycles;
    uint64_t sub_base   = g_hw.sub_cpu.cycles;
    uint64_t mcu_base   = g_hw.mcu.cpu.cycles;
    uint64_t total_cyc  = (target_cycles > frame_base) ? (target_cycles - frame_base) : BUBLBOBL_CYCLES_PER_FRAME;
    uint64_t cyc_line   = total_cyc / BUBLBOBL_SCANLINES;
    if (cyc_line == 0u) cyc_line = BUBLBOBL_CYC_PER_LINE;

    for (int line = 0; line < BUBLBOBL_SCANLINES; line++) {
        if (line == 0) {
            m6803_set_irq(&g_hw.mcu.cpu, 0);
        } else if (line == BUBLBOBL_VBLANK_START) {
            g_hw.sub_cpu.irq_vec = 0x0038u;
            g_hw.sub_cpu.irq_pending = 1u;
            g_hw.sub_irqs++;
            m6803_set_irq(&g_hw.mcu.cpu, 1);
        }

        uint64_t main_target = (line == BUBLBOBL_SCANLINES - 1)
            ? target_cycles
            : (frame_base + (uint64_t)(line + 1) * cyc_line);
        uint64_t sub_target = sub_base + (uint64_t)(line + 1) * BUBLBOBL_CYC_PER_LINE;
        uint64_t mcu_target = mcu_base + (uint64_t)(line + 1) * BUBLBOBL_MCU_CYC_PER_LINE;

        if (main_cpu->irq_pending && main_cpu->im == 2u) {
            bublbobl_hw_refresh_main_irq_vec(&g_hw, main_cpu);
        }
        game_z80_run(main_cpu, main_target);
        if (main_cpu->missing_hit) {
            break;
        }
        if (main_cpu->cycles < main_target) {
            main_cpu->cycles = main_target;
        }

        if (!g_hw.sub_in_reset) {
            if (!g_hw.sub_cpu.missing_hit && g_hw.sub_cpu.cycles < sub_target) {
                bublbobl_sub_z80_run(&g_hw.sub_cpu, sub_target);
                if (g_hw.sub_cpu.missing_hit) {
                    g_hw.sub_missing++;
                    fprintf(stderr, "[SUB-MISSING] Bubble Bobble sub Z80 PC=0x%04X from 0x%04X\n",
                            (unsigned)g_hw.sub_cpu.missing_key, (unsigned)g_hw.sub_cpu.missing_from_key);
                }
            }
            if (g_hw.sub_cpu.cycles < sub_target) {
                g_hw.sub_cpu.cycles = sub_target;
            }
        } else {
            g_hw.sub_cpu.cycles = sub_target;
        }

        bublbobl_mcu_run_to(&g_hw.mcu, mcu_target);
    }
}

static void bublbobl_render_frame(const Z80CPU *cpu) {
    bublbobl_video_render_frame(&g_vid, cpu, &g_hw);
}

static const uint32_t *bublbobl_get_framebuffer(void) {
    return g_vid.fb;
}

static int bublbobl_save_ppm(const char *path) {
    return bublbobl_video_save_ppm(&g_vid, path);
}

static size_t bublbobl_state_size(void) {
    return sizeof(BublboblSaveState);
}

static int bublbobl_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(BublboblSaveState)) return 0;
    BublboblSaveState *st = (BublboblSaveState *)dst;
    memset(st, 0, sizeof(*st));

    memcpy(st->vram_objram, &g_last_cpu->mem[0xC000], sizeof(st->vram_objram));
    memcpy(st->share1, g_hw.share1, sizeof(st->share1));
    memcpy(st->paletteram, g_hw.paletteram, sizeof(st->paletteram));
    memcpy(st->mcu_sharedram, g_hw.mcu_sharedram, sizeof(st->mcu_sharedram));

    st->sub_af = g_hw.sub_cpu.af.w; st->sub_bc = g_hw.sub_cpu.bc.w;
    st->sub_de = g_hw.sub_cpu.de.w; st->sub_hl = g_hw.sub_cpu.hl.w;
    st->sub_af2 = g_hw.sub_cpu.af2.w; st->sub_bc2 = g_hw.sub_cpu.bc2.w;
    st->sub_de2 = g_hw.sub_cpu.de2.w; st->sub_hl2 = g_hw.sub_cpu.hl2.w;
    st->sub_ix = g_hw.sub_cpu.ix.w; st->sub_iy = g_hw.sub_cpu.iy.w;
    st->sub_sp = g_hw.sub_cpu.sp; st->sub_pc = g_hw.sub_cpu.pc;
    st->sub_i = g_hw.sub_cpu.i; st->sub_r = g_hw.sub_cpu.r;
    st->sub_iff1 = g_hw.sub_cpu.iff1; st->sub_iff2 = g_hw.sub_cpu.iff2;
    st->sub_im = g_hw.sub_cpu.im; st->sub_halted = g_hw.sub_cpu.halted;
    st->sub_nmi_pending = g_hw.sub_cpu.nmi_pending;
    st->sub_irq_pending = g_hw.sub_cpu.irq_pending;
    st->sub_ei_delay = g_hw.sub_cpu.ei_delay;
    st->sub_cycles = g_hw.sub_cpu.cycles;

    st->bank_reg = g_hw.bank_reg;
    st->sub_in_reset = g_hw.sub_in_reset;
    st->video_enable = g_hw.video_enable;
    st->flip_screen = g_hw.flip_screen;

    bublbobl_mcu_save(&g_hw.mcu, &st->mcu);
    bublbobl_audio_save(&g_hw.audio, &st->audio);
    return 1;
}

static int bublbobl_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(BublboblSaveState)) return 0;
    const BublboblSaveState *st = (const BublboblSaveState *)src;
    g_last_cpu = cpu;

    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0000], g_hw.main_fixed, sizeof(g_hw.main_fixed));
    memcpy(&cpu->mem[0xC000], st->vram_objram, sizeof(st->vram_objram));

    g_hw.bank_reg = st->bank_reg;
    g_hw.sub_in_reset = st->sub_in_reset;
    g_hw.video_enable = st->video_enable;
    g_hw.flip_screen = st->flip_screen;
    uint8_t bank = (uint8_t)((g_hw.bank_reg ^ 4u) & 7u);
    cpu->rom_bank = bank;
    if (bank < 4u) {
        memcpy(&cpu->mem[0x8000], g_hw.main_banks[bank], 0x4000);
    } else {
        memset(&cpu->mem[0x8000], 0xFF, 0x4000);
    }

    memset(&g_hw.sub_cpu, 0, sizeof(g_hw.sub_cpu));
    memcpy(&g_hw.sub_cpu.mem[0x0000], g_hw.sub_rom, sizeof(g_hw.sub_rom));
    g_hw.sub_cpu.af.w = st->sub_af; g_hw.sub_cpu.bc.w = st->sub_bc;
    g_hw.sub_cpu.de.w = st->sub_de; g_hw.sub_cpu.hl.w = st->sub_hl;
    g_hw.sub_cpu.af2.w = st->sub_af2; g_hw.sub_cpu.bc2.w = st->sub_bc2;
    g_hw.sub_cpu.de2.w = st->sub_de2; g_hw.sub_cpu.hl2.w = st->sub_hl2;
    g_hw.sub_cpu.ix.w = st->sub_ix; g_hw.sub_cpu.iy.w = st->sub_iy;
    g_hw.sub_cpu.sp = st->sub_sp; g_hw.sub_cpu.pc = st->sub_pc;
    g_hw.sub_cpu.i = st->sub_i; g_hw.sub_cpu.r = st->sub_r;
    g_hw.sub_cpu.iff1 = st->sub_iff1; g_hw.sub_cpu.iff2 = st->sub_iff2;
    g_hw.sub_cpu.im = st->sub_im; g_hw.sub_cpu.halted = st->sub_halted;
    g_hw.sub_cpu.nmi_pending = st->sub_nmi_pending;
    g_hw.sub_cpu.irq_pending = st->sub_irq_pending;
    g_hw.sub_cpu.ei_delay = st->sub_ei_delay;
    g_hw.sub_cpu.irq_vec = 0x0038u;
    g_hw.sub_cpu.cycles = st->sub_cycles;

    memcpy(g_hw.share1, st->share1, sizeof(st->share1));
    memcpy(g_hw.paletteram, st->paletteram, sizeof(st->paletteram));
    memcpy(g_hw.mcu_sharedram, st->mcu_sharedram, sizeof(st->mcu_sharedram));
    bublbobl_hw_update_palette(&g_hw);

    bublbobl_apply_config(cfg);
    g_hw.in0 = 0x03u;
    g_hw.in1 = 0xFFu;
    g_hw.in2 = 0xFFu;
    g_coin_prev = 0u;
    g_coin_pulse = 0u;

    bublbobl_mcu_restore(&g_hw.mcu, &st->mcu);
    bublbobl_audio_restore(&g_hw.audio, &st->audio);
    bublbobl_hw_attach(&g_hw, cpu);
    cpu->missing_path = missing_path;
    return 1;
}

static void bublbobl_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("mirq=%llu sirq=%llu snmi=%llu bnk=%llu | mcu_irq=%llu sh_r/w=%llu/%llu fc85=%02X | "
           "cmd=%llu snd_nmi=%llu snd_irq=%llu opn=%llu opl=%llu peak=%d wo=%d | miss sub=%llu snd=%llu mcu=%llu",
           (unsigned long long)g_hw.main_irqs,
           (unsigned long long)g_hw.sub_irqs,
           (unsigned long long)g_hw.sub_nmis,
           (unsigned long long)g_hw.bank_writes,
           (unsigned long long)g_hw.mcu.irq_triggers,
           (unsigned long long)g_hw.mcu.shram_reads,
           (unsigned long long)g_hw.mcu.shram_writes,
           (unsigned)g_hw.mcu_sharedram[0x85],
           (unsigned long long)g_hw.audio.main_cmds,
           (unsigned long long)g_hw.audio.snd_nmis,
           (unsigned long long)g_hw.audio.snd_irqs,
           (unsigned long long)g_hw.audio.ym2203_writes,
           (unsigned long long)g_hw.audio.ym3526_writes,
           (int)g_hw.audio.peak_sample,
#ifdef _WIN32
           (int)g_hw.audio.waveout_open,
#else
           0,
#endif
           (unsigned long long)g_hw.sub_missing,
           (unsigned long long)g_hw.audio.snd_missing,
           (unsigned long long)g_hw.mcu.mcu_missing);
}

static const GameDriver g_bublbobl_driver = {
    .id                  = "bublbobl",
    .title               = "Bubble Bobble (Japan, Ver 0.1)",
    .default_cfg         = "games/bublbobl/bublbobl.cfg",
    .default_rom_dir     = "rom/bublbobl",
    .default_missing     = "faltantes_bublbobl.txt",
    .default_quicksave   = "quicksave_bublbobl.bin",
    .default_shot        = "screenshot_bublbobl.ppm",
    .fb_w                = BUBLBOBL_FB_W,
    .fb_h                = BUBLBOBL_FB_H,
    .target_hz           = BUBLBOBL_TARGET_HZ,
    .cycles_per_frame    = BUBLBOBL_CYCLES_PER_FRAME,
    .state_magic         = BUBLBOBL_STATE_MAGIC,
    .state_version       = BUBLBOBL_STATE_VERSION,
    .load_roms           = bublbobl_load_roms,
    .reset               = bublbobl_reset,
    .apply_config        = bublbobl_apply_config,
    .set_inputs          = bublbobl_set_inputs,
    .on_vblank           = bublbobl_on_vblank,
    .audio_open          = bublbobl_audio_open,
    .audio_close         = bublbobl_audio_close,
    .audio_set_muted     = bublbobl_audio_set_muted,
    .audio_is_muted      = bublbobl_audio_is_muted,
    .audio_clear_buffers = bublbobl_audio_clear_buffers,
    .audio_catchup       = bublbobl_audio_catchup,
    .audio_submit        = bublbobl_audio_submit,
    .audio_set_speed     = bublbobl_audio_set_speed,
    .render_frame        = bublbobl_render_frame,
    .get_framebuffer     = bublbobl_get_framebuffer,
    .save_ppm            = bublbobl_save_ppm,
    .state_size          = bublbobl_state_size,
    .save_state          = bublbobl_save_state,
    .load_state          = bublbobl_load_state,
    .print_test_stats    = bublbobl_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "Bubble",
    .btn2_label          = "Jump",
    .has_difficulty      = 1,
    .run_frame_z80       = bublbobl_run_frame,
};

const GameDriver *game_get_driver(void) {
    return &g_bublbobl_driver;
}

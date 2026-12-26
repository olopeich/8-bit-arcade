#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Black Tiger timing from MAME src/mame/capcom/blktiger.cpp:766-777:
 *   XTAL = 24.0 MHz, Z80 = XTAL / 4 = 6.0 MHz
 *   HTOTAL = 384, VTOTAL = 262 -> 59.6374 Hz
 *   100,608 Z80 cycles/frame
 */
#define BLKTIGER_TARGET_HZ     (6000000.0 / (384.0 * 262.0))
#define BLKTIGER_STATE_MAGIC   0x54535442u /* "BTST" little-endian */
#define BLKTIGER_STATE_VERSION 1u

typedef struct {
    uint8_t           ram[0x3000]; /* 0xD000..0xFFFF (TX VRAM, palette, work RAM, sprite RAM) */
    BlktigerHW        hw;
    BlktigerAudioSave audio;
} BlktigerStateBlob;

static uint8_t       g_fixed_rom[0x8000]; /* bdu-01a.5e (32 KB fixed Z80 ROM) */
static BlktigerHW    g_hw;
static BlktigerVideo g_video;
static BlktigerAudio g_audio;
static Z80CPU       *g_last_cpu = NULL;

static uint8_t blktiger_dsw0_from_cfg(const DkongConfig *cfg) {
    /* DSW0 (SW1, MAME blktiger.cpp:628-652):
     *   bits 0-2: Coin A (0x07=1C/1C, 0x02=2C/1C, 0x01=3C/1C, 0x00=4C/1C, 0x06=1C/2C, 0x05=1C/3C, 0x04=1C/4C)
     *   bits 3-5: Coin B (0x38=1C/1C)
     *   bit 6:    Flip Screen (0x40=Off)
     *   bit 7:    Test (0x80=Off)
     */
    if (!cfg) {
        return 0xFFu;
    }
    uint8_t v = 0xF8u; /* Coin B 1C/1C, Flip Off, Test Off */
    switch (cfg->coinage) {
        case 0:  v |= 0x07u; break; /* 1C_1C */
        case 1:  v |= 0x02u; break; /* 2C_1C */
        case 2:  v |= 0x01u; break; /* 3C_1C */
        case 3:  v |= 0x00u; break; /* 4C_1C */
        case 5:  v |= 0x06u; break; /* 1C_2C */
        case 6:  v |= 0x05u; break; /* 1C_3C */
        case 7:  v |= 0x04u; break; /* 1C_4C */
        default: v |= 0x07u; break;
    }
    return v;
}

static uint8_t blktiger_dsw1_from_cfg(const DkongConfig *cfg) {
    /* DSW1 (SW2, MAME blktiger.cpp:654-677):
     *   bits 0-1: Lives (0x02=2, 0x03=3, 0x01=5, 0x00=7)
     *   bits 2-4: Difficulty (0x1C=1 Easiest .. 0x0C=5 Normal .. 0x00=8 Hardest)
     *   bit 5:    Demo Sounds (0x20=On)
     *   bit 6:    Allow Continue (0x40=Yes)
     *   bit 7:    Cabinet (0x00=Upright, 0x80=Cocktail)
     */
    if (!cfg) {
        return 0x6Fu;
    }
    uint8_t v = 0x60u; /* Demo Sounds ON, Allow Continue YES */
    switch (cfg->lives) {
        case 3:  v |= 0x03u; break; /* 3 lives */
        case 4:
        case 5:  v |= 0x01u; break; /* 5 lives */
        case 6:  v |= 0x00u; break; /* 7 lives */
        default: v |= 0x03u; break;
    }
    switch (cfg->difficulty) {
        case 0:  v |= 0x18u; break; /* Easy (2) */
        case 1:  v |= 0x0Cu; break; /* Normal (5) */
        case 2:  v |= 0x08u; break; /* Hard (6) */
        case 3:  v |= 0x00u; break; /* Very Hard (8) */
        default: v |= 0x0Cu; break;
    }
    if (cfg->cabinet == 0) {
        v |= 0x80u; /* Cocktail */
    }
    return v;
}

static int load_rom_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open ROM: %s\n", path);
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

static int blktiger_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "bdu-01a.5e", g_fixed_rom, sizeof(g_fixed_rom))) return 0;
    if (!blktiger_hw_load_roms(rom_dir)) return 0;
    if (!blktiger_video_load_roms(&g_video, rom_dir)) return 0;
    if (!blktiger_audio_load_roms(&g_audio, rom_dir)) return 0;
    blktiger_audio_bind(&g_audio);
    return 1;
}

static void blktiger_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_fixed_rom, sizeof(g_fixed_rom));
    z80_reset(cpu);

    blktiger_hw_init(&g_hw);
    g_hw.dsw0 = blktiger_dsw0_from_cfg(cfg);
    g_hw.dsw1 = blktiger_dsw1_from_cfg(cfg);
    g_hw.dsw2 = 0xFFu;
    blktiger_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    blktiger_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void blktiger_apply_config(const DkongConfig *cfg) {
    g_hw.dsw0 = blktiger_dsw0_from_cfg(cfg);
    g_hw.dsw1 = blktiger_dsw1_from_cfg(cfg);
}

static void blktiger_set_inputs(const GameInputs *in) {
    /* Active-low inputs matching MAME blktiger.cpp:598-626 */
    uint8_t in0 = 0xF7u; /* bit 3 (vblank) masked out in blktiger_port_r */
    uint8_t in1 = 0xFFu;

    if (in->start1) in0 &= (uint8_t)~0x01u;
    if (in->start2) in0 &= (uint8_t)~0x02u;

    if (in->coin && !g_hw.coin_prev) {
        g_hw.coin_pulse = 3u;
    }
    g_hw.coin_prev = in->coin ? 1u : 0u;
    if (g_hw.coin_pulse > 0u) {
        in0 &= (uint8_t)~0x40u;
        g_hw.coin_pulse--;
    }

    if (in->right)   in1 &= (uint8_t)~0x01u;
    if (in->left)    in1 &= (uint8_t)~0x02u;
    if (in->down)    in1 &= (uint8_t)~0x04u;
    if (in->up)      in1 &= (uint8_t)~0x08u;
    if (in->jump)    in1 &= (uint8_t)~0x10u; /* Button 1: Attack */
    if (in->button2) in1 &= (uint8_t)~0x20u; /* Button 2: Jump */

    g_hw.in0 = in0;
    g_hw.in1 = in1;
    g_hw.in2 = 0xFFu;
}

static void blktiger_run_frame(Z80CPU *cpu, uint64_t target_cycles) {
    blktiger_hw_step_frame(cpu, &g_hw, target_cycles);
}

static void blktiger_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* Scanline 112 & 240 IRQs driven by blktiger_hw_step_frame */
}

static void blktiger_render_frame(const Z80CPU *cpu) {
    blktiger_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *blktiger_get_framebuffer(void) {
    return g_video.fb;
}

static int blktiger_save_ppm(const char *path) {
    return blktiger_video_save_ppm(&g_video, path);
}

static size_t blktiger_state_size(void) {
    return sizeof(BlktigerStateBlob);
}

static int blktiger_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(BlktigerStateBlob)) {
        return 0;
    }
    BlktigerStateBlob *st = (BlktigerStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, &g_last_cpu->mem[0xD000], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    blktiger_audio_save(&g_audio, &st->audio);
    return 1;
}

static int blktiger_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(BlktigerStateBlob)) {
        return 0;
    }
    const BlktigerStateBlob *st = (const BlktigerStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_fixed_rom, sizeof(g_fixed_rom));
    memcpy(&cpu->mem[0xD000], st->ram, sizeof(st->ram));

    g_hw = st->hw;
    g_hw.dsw0 = blktiger_dsw0_from_cfg(cfg);
    g_hw.dsw1 = blktiger_dsw1_from_cfg(cfg);
    g_hw.dsw2 = 0xFFu;
    g_hw.in0 = 0xF7u;
    g_hw.in1 = 0xFFu;
    g_hw.in2 = 0xFFu;
    g_hw.coin_prev = 0u;
    g_hw.coin_pulse = 0u;
    blktiger_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    blktiger_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void blktiger_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu dma=%llu mcu=%llu bnk=%llu | snd_irq=%llu ym0_wr=%llu ym1_wr=%llu peak=%d snd_miss=%llu",
           (unsigned long long)g_hw.main_irqs,
           (unsigned long long)g_hw.spr_dma_count,
           (unsigned long long)g_hw.mcu_writes,
           (unsigned long long)g_hw.bank_switches,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.ym[0].reg_writes,
           (unsigned long long)g_audio.ym[1].reg_writes,
           (int)g_audio.peak_sample,
           (unsigned long long)g_audio.snd_missing);
}

static const GameDriver g_blktiger_driver = {
    .id                  = "blktiger",
    .title               = "Black Tiger (US, Capcom 1987)",
    .default_cfg         = "games/blktiger/blktiger.cfg",
    .default_rom_dir     = "rom/blktiger",
    .default_missing     = "faltantes_blktiger.txt",
    .default_quicksave   = "quicksave_blktiger.bin",
    .default_shot        = "screenshot_blktiger.ppm",
    .fb_w                = BLKTIGER_FB_W,
    .fb_h                = BLKTIGER_FB_H,
    .target_hz           = BLKTIGER_TARGET_HZ,
    .cycles_per_frame    = BLKTIGER_CYCLES_PER_FRAME,
    .state_magic         = BLKTIGER_STATE_MAGIC,
    .state_version       = BLKTIGER_STATE_VERSION,
    .load_roms           = blktiger_load_roms,
    .reset               = blktiger_reset,
    .apply_config        = blktiger_apply_config,
    .set_inputs          = blktiger_set_inputs,
    .on_vblank           = blktiger_on_vblank,
    .audio_open          = blktiger_audio_open,
    .audio_close         = blktiger_audio_close,
    .audio_set_muted     = blktiger_audio_set_muted,
    .audio_is_muted      = blktiger_audio_is_muted,
    .audio_clear_buffers = blktiger_audio_clear_buffers,
    .audio_catchup       = blktiger_audio_catchup,
    .audio_submit        = blktiger_audio_submit,
    .audio_set_speed     = blktiger_audio_set_speed,
    .render_frame        = blktiger_render_frame,
    .get_framebuffer     = blktiger_get_framebuffer,
    .save_ppm            = blktiger_save_ppm,
    .state_size          = blktiger_state_size,
    .save_state          = blktiger_save_state,
    .load_state          = blktiger_load_state,
    .print_test_stats    = blktiger_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "Attack",
    .btn2_label          = "Jump",
    .has_difficulty      = 1,
    .has_overclock       = 0,
    .run_frame_z80       = blktiger_run_frame,
};

const GameDriver *game_get_driver(void) {
    return &g_blktiger_driver;
}

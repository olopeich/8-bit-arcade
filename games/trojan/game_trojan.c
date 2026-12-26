#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Trojan timing from MAME src/mame/capcom/lwings.cpp:1200-1210:
 *   XTAL = 12 MHz, Z80 = 3 MHz, Pixel = 6 MHz
 *   HTOTAL = 384, VTOTAL = 282 -> 55.4078014 Hz
 *   54,144 Z80 cycles/frame
 */
#define TROJAN_TARGET_HZ     (6000000.0 / (384.0 * 282.0))
#define TROJAN_STATE_MAGIC   0x54535254u /* "TRST" little-endian */
#define TROJAN_STATE_VERSION 2u

typedef struct {
    uint8_t         ram[0x3800]; /* 0xC000..0xF7FF (Work, Sprite, FG, BG1, Palette RAM) */
    TrojanHW        hw;
    TrojanAudioSave audio;
} TrojanStateBlob;

static uint8_t     g_fixed_rom[0x8000]; /* tb_04.10n (32 KB fixed Z80 ROM) */
static TrojanHW    g_hw;
static TrojanVideo g_video;
static TrojanAudio g_audio;
static Z80CPU     *g_last_cpu = NULL;

static uint8_t trojan_dswa_from_cfg(const DkongConfig *cfg) {
    /* DSWA (0xF80C, MAME lwings.cpp:950-1000):
     *   bits 0-1: Coin A (0x03=1C/1C, 0x00=2C/1C, 0x02=1C/2C, 0x01=1C/3C)
     *   bits 2-3: Coin B (0x0C=1C/1C)
     *   bits 4-5: Lives  (0x20=2, 0x30=3, 0x10=4, 0x00=5)
     *   bit 6:    Flip Screen (0x40=Off)
     *   bit 7:    Continue (0x80=Yes)
     */
    if (!cfg) {
        return 0xFFu;
    }
    uint8_t v = 0xCCu; /* Coin B 1C/1C, Flip Off, Continue Yes */
    switch (cfg->coinage) {
        case 0:  v |= 0x03u; break; /* 1C_1C */
        case 1:  v |= 0x00u; break; /* 2C_1C */
        case 5:  v |= 0x02u; break; /* 1C_2C */
        case 6:  v |= 0x01u; break; /* 1C_3C */
        default: v |= 0x03u; break;
    }
    switch (cfg->lives) {
        case 2:  v |= 0x20u; break;
        case 3:  v |= 0x30u; break;
        case 4:  v |= 0x10u; break;
        case 5:
        case 6:  v |= 0x00u; break;
        default: v |= 0x30u; break;
    }
    return v;
}

static uint8_t trojan_dswb_from_cfg(const DkongConfig *cfg) {
    /* DSWB (0xF80B, MAME lwings.cpp:1002-1025):
     *   bits 0-1: Cabinet (0x00=Upright 1P, 0x02=Upright 2P, 0x03=Cocktail)
     *   bits 2-4: Bonus   (0x1C=30K/60K default)
     *   bits 5-7: unused  (0xE0)
     */
    if (!cfg) {
        return 0xFCu;
    }
    uint8_t v = 0xFCu; /* Bonus 30K/60K, unused bits high */
    if (cfg->cabinet == 0) {
        v |= 0x03u; /* Cocktail */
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

static int trojan_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "tb_04.10n", g_fixed_rom, sizeof(g_fixed_rom))) return 0;
    if (!trojan_hw_load_roms(rom_dir)) return 0;
    if (!trojan_video_load_roms(&g_video, rom_dir)) return 0;
    if (!trojan_audio_load_roms(&g_audio, rom_dir)) return 0;
    trojan_audio_bind(&g_audio);
    return 1;
}

static void trojan_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_fixed_rom, sizeof(g_fixed_rom));
    z80_reset(cpu);

    trojan_hw_init(&g_hw);
    g_hw.dswa = trojan_dswa_from_cfg(cfg);
    g_hw.dswb = trojan_dswb_from_cfg(cfg);
    trojan_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    trojan_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void trojan_apply_config(const DkongConfig *cfg) {
    g_hw.dswa = trojan_dswa_from_cfg(cfg);
    g_hw.dswb = trojan_dswb_from_cfg(cfg);
}

static void trojan_set_inputs(const GameInputs *in) {
    /* Active-low inputs matching MAME lwings.cpp */
    uint8_t svc = 0xFFu;
    uint8_t p1  = 0xFFu;

    if (in->start1) svc &= (uint8_t)~0x01u;
    if (in->start2) svc &= (uint8_t)~0x02u;

    if (in->coin && !g_hw.coin_prev) {
        g_hw.coin_pulse = 3u;
    }
    g_hw.coin_prev = in->coin ? 1u : 0u;
    if (g_hw.coin_pulse > 0u) {
        svc &= (uint8_t)~0x40u;
        g_hw.coin_pulse--;
    }

    if (in->right)   p1 &= (uint8_t)~0x01u;
    if (in->left)    p1 &= (uint8_t)~0x02u;
    if (in->down)    p1 &= (uint8_t)~0x04u;
    if (in->up)      p1 &= (uint8_t)~0x08u;
    if (in->jump)    p1 &= (uint8_t)~0x10u; /* Button 1: Sword */
    if (in->button2) p1 &= (uint8_t)~0x20u; /* Button 2: Shield */

    g_hw.in_service = svc;
    g_hw.in_p1 = p1;
    g_hw.in_p2 = 0xFFu;
}

static void trojan_run_frame(Z80CPU *cpu, uint64_t target_cycles) {
    trojan_hw_step_frame(cpu, &g_hw, target_cycles);
}

static void trojan_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* Scanline events driven by trojan_hw_step_frame */
}

static void trojan_render_frame(const Z80CPU *cpu) {
    trojan_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *trojan_get_framebuffer(void) {
    return g_video.fb;
}

static int trojan_save_ppm(const char *path) {
    return trojan_video_save_ppm(&g_video, path);
}

static size_t trojan_state_size(void) {
    return sizeof(TrojanStateBlob);
}

static int trojan_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(TrojanStateBlob)) {
        return 0;
    }
    TrojanStateBlob *st = (TrojanStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, &g_last_cpu->mem[0xC000], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    trojan_audio_save(&g_audio, &st->audio);
    return 1;
}

static int trojan_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                             const void *src, size_t size) {
    if (size != sizeof(TrojanStateBlob)) {
        return 0;
    }
    const TrojanStateBlob *st = (const TrojanStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_fixed_rom, sizeof(g_fixed_rom));
    memcpy(&cpu->mem[0xC000], st->ram, sizeof(st->ram));

    g_hw = st->hw;
    g_hw.dswa = trojan_dswa_from_cfg(cfg);
    g_hw.dswb = trojan_dswb_from_cfg(cfg);
    g_hw.in_service = 0xFFu;
    g_hw.in_p1 = 0xFFu;
    g_hw.in_p2 = 0xFFu;
    g_hw.coin_prev = 0u;
    g_hw.coin_pulse = 0u;
    trojan_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    trojan_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void trojan_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu nmi=%llu dma=%llu bnk=%llu | snd_irq=%llu adpcm_irq=%llu ym0=%llu ym1=%llu msm=%llu snd_miss=%llu adpcm_miss=%llu peak=%d",
           (unsigned long long)g_hw.main_irqs,
           (unsigned long long)g_hw.main_nmis,
           (unsigned long long)g_hw.spr_dma_count,
           (unsigned long long)g_hw.bank_switches,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.adpcm_irqs,
           (unsigned long long)g_audio.ym[0].reg_writes,
           (unsigned long long)g_audio.ym[1].reg_writes,
           (unsigned long long)g_audio.msm_writes,
           (unsigned long long)g_audio.snd_missing,
           (unsigned long long)g_audio.adpcm_missing,
           (int)g_audio.peak_sample);
}

static const GameDriver g_trojan_driver = {
    .id                  = "trojan",
    .title               = "Trojan (US set 1, Capcom 1986)",
    .default_cfg         = "games/trojan/trojan.cfg",
    .default_rom_dir     = "rom/trojan",
    .default_missing     = "faltantes_trojan.txt",
    .default_quicksave   = "quicksave_trojan.bin",
    .default_shot        = "screenshot_trojan.ppm",
    .fb_w                = TROJAN_FB_W,
    .fb_h                = TROJAN_FB_H,
    .target_hz           = TROJAN_TARGET_HZ,
    .cycles_per_frame    = TROJAN_CYCLES_PER_FRAME,
    .state_magic         = TROJAN_STATE_MAGIC,
    .state_version       = TROJAN_STATE_VERSION,
    .load_roms           = trojan_load_roms,
    .reset               = trojan_reset,
    .apply_config        = trojan_apply_config,
    .set_inputs          = trojan_set_inputs,
    .on_vblank           = trojan_on_vblank,
    .audio_open          = trojan_audio_open,
    .audio_close         = trojan_audio_close,
    .audio_set_muted     = trojan_audio_set_muted,
    .audio_is_muted      = trojan_audio_is_muted,
    .audio_clear_buffers = trojan_audio_clear_buffers,
    .audio_catchup       = trojan_audio_catchup,
    .audio_submit        = trojan_audio_submit,
    .audio_set_speed     = trojan_audio_set_speed,
    .render_frame        = trojan_render_frame,
    .get_framebuffer     = trojan_get_framebuffer,
    .save_ppm            = trojan_save_ppm,
    .state_size          = trojan_state_size,
    .save_state          = trojan_save_state,
    .load_state          = trojan_load_state,
    .print_test_stats    = trojan_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "Sword",
    .btn2_label          = "Shield",
    .has_difficulty      = 0,
    .has_overclock       = 0,
    .run_frame_z80       = trojan_run_frame,
};

const GameDriver *game_get_driver(void) {
    return &g_trojan_driver;
}

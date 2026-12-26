#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Commando timing from MAME src/mame/capcom/commando.cpp:575-595:
 *   XTAL   = 12.0 MHz, Z80 = XTAL / 4 = 3.0 MHz
 *   PIXEL  = XTAL / 2 = 6.0 MHz, HTOTAL = 384, VTOTAL = 262 -> 59.6374 Hz
 *   50,304 Z80 cycles/frame
 */
#define COMMANDO_TARGET_HZ     (12000000.0 / (2.0 * 384.0 * 262.0))
#define COMMANDO_STATE_MAGIC   0x54534D43u /* "CMST" little-endian */
#define COMMANDO_STATE_VERSION 1u

typedef struct {
    uint8_t           ram[0x3000]; /* 0xD000..0xFFFF (FG/BG video+color, work RAM, sprites) */
    CommandoHW        hw;
    CommandoAudioSave audio;
} CommandoStateBlob;

static uint8_t       g_rom_backup[0xC000]; /* 48 KB raw Z80 ROM (data reads) */
static CommandoHW    g_hw;
static CommandoVideo g_video;
static CommandoAudio g_audio;
static Z80CPU       *g_last_cpu = NULL;

static uint8_t commando_dsw1_from_cfg(const DkongConfig *cfg) {
    /* DSW1 (0xC003, MAME commando.cpp:421-441):
     *   bit 0-1: Starting Area (0x03 = Forest 1)
     *   bit 2-3: Lives (0x04=2, 0x0C=3, 0x08=4, 0x00=5)
     *   bit 4-5: Coin B (0x30 = 1C_1C)
     *   bit 6-7: Coin A (0xC0=1C_1C, 0x00=2C_1C, 0x40=1C_2C, 0x80=1C_3C)
     */
    if (!cfg) {
        return 0xFFu;
    }
    uint8_t v = 0x33u; /* Forest 1, Coin B 1C_1C */
    switch (cfg->lives) {
        case 3:  v |= 0x0Cu; break;
        case 4:  v |= 0x08u; break;
        case 5:
        case 6:  v |= 0x00u; break;
        default: v |= 0x0Cu; break;
    }
    switch (cfg->coinage) {
        case 0:  v |= 0xC0u; break; /* 1C_1C */
        case 1:  v |= 0x00u; break; /* 2C_1C */
        case 5:  v |= 0x40u; break; /* 1C_2C */
        case 6:  v |= 0x80u; break; /* 1C_3C */
        default: v |= 0xC0u; break;
    }
    return v;
}

static uint8_t commando_dsw2_from_cfg(const DkongConfig *cfg) {
    /* DSW2 (0xC004, MAME commando.cpp:443-465):
     *   bit 0-2: Bonus (7=10K/50K+, 5=20K/60K+, 6=30K/70K+, 4=40K/100K+)
     *   bit 3:   Demo Sounds (0x08 = On)
     *   bit 4:   Difficulty (0x10 = Normal, 0x00 = Difficult)
     *   bit 5:   Flip Screen (0x00 = Off)
     *   bit 6-7: Cabinet (0x00 = Upright, 0xC0 = Cocktail)
     */
    if (!cfg) {
        return 0x1Fu;
    }
    uint8_t v = 0x08u; /* Demo sounds ON, Flip Screen OFF */
    switch (cfg->bonus) {
        case 7000:  v |= 0x07u; break; /* 10K 50K+ */
        case 10000: v |= 0x05u; break; /* 20K 60K+ */
        case 15000: v |= 0x06u; break; /* 30K 70K+ */
        case 20000: v |= 0x04u; break; /* 40K 100K+ */
        default:    v |= 0x07u; break;
    }
    if (cfg->difficulty <= 1) {
        v |= 0x10u; /* Normal */
    }
    if (cfg->cabinet == 0) {
        v |= 0xC0u; /* Cocktail */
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

static int commando_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "cm04.9m", &g_rom_backup[0x0000], 0x8000)) return 0;
    if (!load_rom_exact(rom_dir, "cm03.8m", &g_rom_backup[0x8000], 0x4000)) return 0;
    if (!commando_hw_load_roms(&g_hw, rom_dir)) return 0;
    if (!commando_video_load_roms(&g_video, rom_dir)) return 0;
    if (!commando_audio_load_roms(&g_audio, rom_dir)) return 0;
    commando_audio_bind(&g_audio);
    return 1;
}

static void commando_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    z80_reset(cpu);

    commando_hw_init(&g_hw);
    g_hw.dsw1 = commando_dsw1_from_cfg(cfg);
    g_hw.dsw2 = commando_dsw2_from_cfg(cfg);
    commando_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    commando_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void commando_apply_config(const DkongConfig *cfg) {
    g_hw.dsw1 = commando_dsw1_from_cfg(cfg);
    g_hw.dsw2 = commando_dsw2_from_cfg(cfg);
}

static void commando_set_inputs(const GameInputs *in) {
    /* Active-low inputs matching MAME commando.cpp:395-411 */
    uint8_t sys = 0xFFu;
    uint8_t p1  = 0xFFu;

    if (in->start1) sys &= (uint8_t)~0x01u;
    if (in->start2) sys &= (uint8_t)~0x02u;

    if (in->coin && !g_hw.coin_prev) {
        g_hw.coin_pulse = 3u;
    }
    g_hw.coin_prev = in->coin ? 1u : 0u;
    if (g_hw.coin_pulse > 0u) {
        sys &= (uint8_t)~0x80u;
        g_hw.coin_pulse--;
    }

    if (in->right)   p1 &= (uint8_t)~0x01u;
    if (in->left)    p1 &= (uint8_t)~0x02u;
    if (in->down)    p1 &= (uint8_t)~0x04u;
    if (in->up)      p1 &= (uint8_t)~0x08u;
    if (in->jump)    p1 &= (uint8_t)~0x10u; /* Button 1: Fire / Rifle */
    if (in->button2) p1 &= (uint8_t)~0x20u; /* Button 2: Grenade */

    g_hw.sys = sys;
    g_hw.p1  = p1;
    g_hw.p2  = 0xFFu;
}

static void commando_run_frame(Z80CPU *cpu, uint64_t target_cycles) {
    commando_hw_step_frame(cpu, &g_hw, target_cycles);
}

static void commando_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* Interrupts driven by vtb5.6l PROM in commando_hw_step_frame */
}

static void commando_render_frame(const Z80CPU *cpu) {
    commando_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *commando_get_framebuffer(void) {
    return g_video.fb;
}

static int commando_save_ppm(const char *path) {
    return commando_video_save_ppm(&g_video, path);
}

static size_t commando_state_size(void) {
    return sizeof(CommandoStateBlob);
}

static int commando_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(CommandoStateBlob)) {
        return 0;
    }
    CommandoStateBlob *st = (CommandoStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, &g_last_cpu->mem[0xD000], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    commando_audio_save(&g_audio, &st->audio);
    return 1;
}

static int commando_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(CommandoStateBlob)) {
        return 0;
    }
    const CommandoStateBlob *st = (const CommandoStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    memcpy(&cpu->mem[0xD000], st->ram, sizeof(st->ram));

    g_hw = st->hw;
    g_hw.dsw1 = commando_dsw1_from_cfg(cfg);
    g_hw.dsw2 = commando_dsw2_from_cfg(cfg);
    g_hw.sys = 0xFFu;
    g_hw.p1  = 0xFFu;
    g_hw.p2  = 0xFFu;
    g_hw.coin_prev = 0u;
    g_hw.coin_pulse = 0u;
    commando_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    commando_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void commando_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu dma=%llu | snd_irq=%llu ym0_wr=%llu ym1_wr=%llu peak=%d snd_miss=%llu",
           (unsigned long long)g_hw.main_irqs,
           (unsigned long long)g_hw.spr_dma_count,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.ym[0].reg_writes,
           (unsigned long long)g_audio.ym[1].reg_writes,
           (int)g_audio.peak_sample,
           (unsigned long long)g_audio.snd_missing);
}

static const GameDriver g_commando_driver = {
    .id                  = "commando",
    .title               = "Commando (World, Capcom 1985)",
    .default_cfg         = "games/commando/commando.cfg",
    .default_rom_dir     = "rom/commando",
    .default_missing     = "faltantes_commando.txt",
    .default_quicksave   = "quicksave_commando.bin",
    .default_shot        = "screenshot_commando.ppm",
    .fb_w                = COMMANDO_FB_W,
    .fb_h                = COMMANDO_FB_H,
    .target_hz           = COMMANDO_TARGET_HZ,
    .cycles_per_frame    = COMMANDO_CYCLES_PER_FRAME,
    .state_magic         = COMMANDO_STATE_MAGIC,
    .state_version       = COMMANDO_STATE_VERSION,
    .load_roms           = commando_load_roms,
    .reset               = commando_reset,
    .apply_config        = commando_apply_config,
    .set_inputs          = commando_set_inputs,
    .on_vblank           = commando_on_vblank,
    .audio_open          = commando_audio_open,
    .audio_close         = commando_audio_close,
    .audio_set_muted     = commando_audio_set_muted,
    .audio_is_muted      = commando_audio_is_muted,
    .audio_clear_buffers = commando_audio_clear_buffers,
    .audio_catchup       = commando_audio_catchup,
    .audio_submit        = commando_audio_submit,
    .audio_set_speed     = commando_audio_set_speed,
    .render_frame        = commando_render_frame,
    .get_framebuffer     = commando_get_framebuffer,
    .save_ppm            = commando_save_ppm,
    .state_size          = commando_state_size,
    .save_state          = commando_save_state,
    .load_state          = commando_load_state,
    .print_test_stats    = commando_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "FIRE / RIFLE",
    .btn2_label          = "GRENADE",
    .has_difficulty      = 1,
    .run_frame_z80       = commando_run_frame,
};

const GameDriver *game_get_driver(void) {
    return &g_commando_driver;
}

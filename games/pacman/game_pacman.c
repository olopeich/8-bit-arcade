#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Pac-Man timing from MAME src/mame/pacman/pacman.cpp:3707-3737:
 *   XTAL = 18.432 MHz, Z80 = XTAL/6 = 3.072 MHz
 *   PIXEL = XTAL/3 = 6.144 MHz, HTOTAL = 384, VTOTAL = 264 -> 60.6060606 Hz
 *   50,688 Z80 cycles/frame
 */
#define PACMAN_CYCLES_PER_FRAME 50688u
#define PACMAN_TARGET_HZ        (18432000.0 / (3.0 * 384.0 * 264.0))

#define PACMAN_STATE_MAGIC   0x54534D50u /* "PMST" little-endian */
#define PACMAN_STATE_VERSION 1u

typedef struct {
    uint8_t         ram[0x1000]; /* 0x4000..0x4FFF (videoram, colorram, work RAM, spriteram) */
    PacmanHW        hw;
    PacmanAudioSave audio;
} PacmanStateBlob;

static uint8_t     g_rom_backup[0x4000]; /* 16 KB unencrypted Z80 ROM */
static PacmanHW    g_hw;
static PacmanVideo g_video;
static PacmanAudio g_audio;
static Z80CPU     *g_last_cpu = NULL;
static uint8_t     g_cabinet = 1u; /* 1 = Upright, 0 = Cocktail (matches DkongConfig.cabinet) */

static uint8_t pacman_dsw1_from_cfg(const DkongConfig *cfg) {
    /* MAME pacman.cpp:1592-1616:
     *   bits 0..1: Coinage (01=1C/1C, 11=2C/1C, 10=1C/2C, 00=Free Play)
     *   bits 2..3: Lives (00=1, 01=2, 10=3, 11=5)
     *   bits 4..5: Bonus (00=10000, 01=15000, 10=20000, 11=None)
     *   bit  6:    Difficulty (1=Normal, 0=Hard)
     *   bit  7:    Ghost Names (1=Normal, 0=Alternate)
     */
    if (!cfg) {
        return 0xC9u; /* 1C/1C, 3 lives, 10000, Normal, Normal names */
    }
    uint8_t coin;
    switch (cfg->coinage) {
        case 0:  coin = 0x01u; break; /* 1C/1C */
        case 1:
        case 2:
        case 3:
        case 4:  coin = 0x03u; break; /* 2C/1C (closest HW setting for 2C..5C/1C) */
        case 5:
        case 6:
        case 7:  coin = 0x02u; break; /* 1C/2C (closest HW setting for 1C/2C..4C) */
        default: coin = 0x01u; break;
    }
    uint8_t lives;
    if (cfg->lives <= 1) {
        lives = 0x00u; /* 1 life */
    } else if (cfg->lives == 2) {
        lives = 0x04u; /* 2 lives */
    } else if (cfg->lives <= 4) {
        lives = 0x08u; /* 3 lives (Pac-Man HW has 1/2/3/5) */
    } else {
        lives = 0x0Cu; /* 5 lives */
    }
    uint8_t bonus;
    if (cfg->bonus <= 10000) {
        bonus = 0x00u; /* 10000 */
    } else if (cfg->bonus <= 15000) {
        bonus = 0x10u; /* 15000 */
    } else if (cfg->bonus <= 20000) {
        bonus = 0x20u; /* 20000 */
    } else {
        bonus = 0x30u; /* None */
    }
    uint8_t diff = (cfg->difficulty >= 2) ? 0x00u : 0x40u; /* Normal=0x40, Hard=0x00 */
    return (uint8_t)(coin | lives | bonus | diff | 0x80u);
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

static int pacman_load_roms(const char *rom_dir) {
    static const char *const rom_names[4] = {
        "pacman.6e",
        "pacman.6f",
        "pacman.6h",
        "pacman.6j",
    };
    for (int i = 0; i < 4; i++) {
        if (!load_rom_exact(rom_dir, rom_names[i], &g_rom_backup[i * 0x1000], 0x1000)) {
            return 0;
        }
    }
    if (!pacman_video_load_roms(&g_video, rom_dir)) {
        return 0;
    }
    if (!pacman_audio_load_roms(&g_audio, rom_dir)) {
        return 0;
    }
    return 1;
}

static void pacman_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    z80_reset(cpu);
    pacman_hw_init(&g_hw);
    g_cabinet = (!cfg || cfg->cabinet) ? 1u : 0u;
    g_hw.dsw1 = pacman_dsw1_from_cfg(cfg);
    g_hw.dsw2 = 0xFFu;
    pacman_audio_reset(&g_audio, 0);
    g_hw.audio = &g_audio;
    pacman_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void pacman_apply_config(const DkongConfig *cfg) {
    g_cabinet = (!cfg || cfg->cabinet) ? 1u : 0u;
    g_hw.dsw1 = pacman_dsw1_from_cfg(cfg);
    g_hw.dsw2 = 0xFFu;
}

static void pacman_set_inputs(const GameInputs *in) {
    /* Active-low inputs per MAME pacman.cpp:1568-1590 */
    uint8_t in0 = 0xFFu;
    uint8_t in1 = 0xFFu;

    if (in->up)    in0 &= (uint8_t)~0x01u;
    if (in->left)  in0 &= (uint8_t)~0x02u;
    if (in->right) in0 &= (uint8_t)~0x04u;
    if (in->down)  in0 &= (uint8_t)~0x08u;

    /* Rising-edge 3-frame coin pulse */
    if (in->coin && !g_hw.coin_prev) {
        g_hw.coin_pulse = 3u;
    }
    g_hw.coin_prev = in->coin ? 1u : 0u;
    if (g_hw.coin_pulse > 0u) {
        in0 &= (uint8_t)~0x20u;
        g_hw.coin_pulse--;
    }

    if (in->start1) in1 &= (uint8_t)~0x20u;
    if (in->start2) in1 &= (uint8_t)~0x40u;
    if (!g_cabinet) in1 &= (uint8_t)~0x80u; /* bit 7: 1 = Upright, 0 = Cocktail */

    g_hw.in0 = in0;
    g_hw.in1 = in1;
}

static void pacman_on_vblank(Z80CPU *cpu) {
    if (g_hw.irq_mask) {
        if (cpu->im == 2u) {
            uint16_t ptr = (uint16_t)(((uint16_t)cpu->i << 8) | g_hw.irq_vector);
            cpu->irq_vec = rt_r16(cpu, ptr);
        } else {
            cpu->irq_vec = 0x0038u;
        }
        cpu->irq_pending = 1u;
        g_hw.irq_count++;
    }
}

static int  pacman_audio_open(void)             { return pacman_audio_open_waveout(&g_audio); }
static void pacman_audio_close(void)            { pacman_audio_close_waveout(&g_audio); }
static void pacman_audio_set_muted(int m)       { g_audio.muted = m ? 1 : 0; }
static int  pacman_audio_is_muted(void)         { return g_audio.muted; }
static void pacman_audio_clear_bufs(void)       { pacman_audio_clear_buffers(&g_audio); }
static void pacman_audio_catchup_cb(uint64_t c) { pacman_audio_catchup(&g_audio, c); }
static void pacman_audio_submit_cb(void)        { pacman_audio_submit(&g_audio); }
static void pacman_audio_set_speed(double r)    { g_audio.speed_ratio = (r >= 0.85 && r <= 1.15) ? r : 1.0; }

static void pacman_render_frame(const Z80CPU *cpu) {
    pacman_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *pacman_get_framebuffer(void) {
    return g_video.fb;
}

static int pacman_save_ppm(const char *path) {
    return pacman_video_save_ppm(&g_video, path);
}

static size_t pacman_state_size(void) {
    return sizeof(PacmanStateBlob);
}

static int pacman_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(PacmanStateBlob)) {
        return 0;
    }
    PacmanStateBlob *st = (PacmanStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, &g_last_cpu->mem[0x4000], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    pacman_audio_save(&g_audio, &st->audio);
    return 1;
}

static int pacman_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                             const void *src, size_t size) {
    if (size != sizeof(PacmanStateBlob)) {
        return 0;
    }
    const PacmanStateBlob *st = (const PacmanStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    memcpy(&cpu->mem[0x4000], st->ram, sizeof(st->ram));

    g_hw = st->hw;
    g_cabinet = (!cfg || cfg->cabinet) ? 1u : 0u;
    g_hw.dsw1 = pacman_dsw1_from_cfg(cfg);
    g_hw.dsw2 = 0xFFu;
    g_hw.in0 = 0xFFu;
    g_hw.in1 = 0xFFu;
    g_hw.coin_prev = 0u;
    g_hw.coin_pulse = 0u;
    pacman_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    pacman_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void pacman_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu im2=%u vec=0x%04X | wsg_wr=%llu peak=%d",
           (unsigned long long)g_hw.irq_count,
           (unsigned)(g_last_cpu ? g_last_cpu->im : 0u),
           (unsigned)(g_last_cpu ? g_last_cpu->irq_vec : 0u),
           (unsigned long long)g_audio.wsg.st.reg_writes,
           (int)g_audio.peak_sample);
}

static const GameDriver g_pacman_driver = {
    .id                  = "pacman",
    .title               = "Pac-Man (Midway)",
    .default_cfg         = "games/pacman/pacman.cfg",
    .default_rom_dir     = "rom/pacman",
    .default_missing     = "faltantes_pacman.txt",
    .default_quicksave   = "quicksave_pacman.bin",
    .default_shot        = "screenshot_pacman.ppm",
    .fb_w                = PACMAN_FB_W,
    .fb_h                = PACMAN_FB_H,
    .target_hz           = PACMAN_TARGET_HZ,
    .cycles_per_frame    = PACMAN_CYCLES_PER_FRAME,
    .state_magic         = PACMAN_STATE_MAGIC,
    .state_version       = PACMAN_STATE_VERSION,
    .load_roms           = pacman_load_roms,
    .reset               = pacman_reset,
    .apply_config        = pacman_apply_config,
    .set_inputs          = pacman_set_inputs,
    .on_vblank           = pacman_on_vblank,
    .audio_open          = pacman_audio_open,
    .audio_close         = pacman_audio_close,
    .audio_set_muted     = pacman_audio_set_muted,
    .audio_is_muted      = pacman_audio_is_muted,
    .audio_clear_buffers = pacman_audio_clear_bufs,
    .audio_catchup       = pacman_audio_catchup_cb,
    .audio_submit        = pacman_audio_submit_cb,
    .audio_set_speed     = pacman_audio_set_speed,
    .render_frame        = pacman_render_frame,
    .get_framebuffer     = pacman_get_framebuffer,
    .save_ppm            = pacman_save_ppm,
    .state_size          = pacman_state_size,
    .save_state          = pacman_save_state,
    .load_state          = pacman_load_state,
    .print_test_stats    = pacman_print_test_stats,
    .num_buttons         = -1, /* 0 action buttons (4-way joystick only) */
    .has_difficulty      = 1,
};

const GameDriver *game_get_driver(void) {
    return &g_pacman_driver;
}

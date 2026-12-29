#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Galaxian (Namco 1979) timing from MAME galaxian.cpp:
 *   XTAL = 18.432 MHz, Z80 = XTAL/6 = 3.072 MHz
 *   PIXEL = XTAL/3 = 6.144 MHz, HTOTAL = 384, VTOTAL = 264 -> 60.6060606 Hz
 *   50,688 Z80 cycles/frame
 */
#define GALAXIAN_CYCLES_PER_FRAME 50688u
#define GALAXIAN_TARGET_HZ        (18432000.0 / (3.0 * 384.0 * 264.0))

#define GALAXIAN_STATE_MAGIC   0x584C4147u /* "GALX" little-endian */
#define GALAXIAN_STATE_VERSION 2u

typedef struct {
    uint8_t           work_ram[0x0400]; /* 0x4000..0x43FF */
    uint8_t           videoram[0x0400]; /* 0x5000..0x53FF */
    uint8_t           objram[0x0100];   /* 0x5800..0x58FF */
    uint32_t          star_origin;
    GalaxianHW        hw;
    GalaxianAudioSave audio;
} GalaxianStateBlob;

static uint8_t       g_rom_backup[0x2800]; /* 10 KB Z80 ROM */
static GalaxianHW    g_hw;
static GalaxianVideo g_video;
static GalaxianAudio g_audio;
static Z80CPU       *g_last_cpu = NULL;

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

static void galaxian_apply_config(const DkongConfig *cfg) {
    /* MAME galaxian.cpp:3098-3136 (ALL active-HIGH):
     *   IN0 bit 5:     Cabinet (0x00=Upright, 0x20=Cocktail)
     *   IN1 bits 6..7: Coinage (0x00=1C/1C, 0x40=2C/1C, 0x80=1C/2C, 0xC0=Free)
     *   IN2 bits 0..1: Bonus   (0x00=7000, 0x01=10000, 0x02=12000, 0x03=20000)
     *   IN2 bit 2:     Lives   (0x00=2, 0x04=3)
     */
    g_hw.dsw_in0 = (cfg && !cfg->cabinet) ? 0x20u : 0x00u;

    uint8_t coin = 0x00u;
    if (cfg) {
        if (cfg->coinage >= 1 && cfg->coinage <= 4) coin = 0x40u;
        else if (cfg->coinage >= 5)                 coin = 0x80u;
    }
    g_hw.dsw_in1 = coin;

    uint8_t bonus = 0x00u;
    if (cfg) {
        if (cfg->bonus <= 7000)       bonus = 0x00u;
        else if (cfg->bonus <= 10000) bonus = 0x01u;
        else if (cfg->bonus <= 15000) bonus = 0x02u;
        else                          bonus = 0x03u;
    }
    uint8_t lives = (!cfg || cfg->lives >= 3) ? 0x04u : 0x00u;
    g_hw.dsw_in2 = (uint8_t)(bonus | lives);
}

static int galaxian_load_roms(const char *rom_dir) {
    static const struct { const char *name; uint32_t off; } k_roms[5] = {
        { "galmidw.u", 0x0000u },
        { "galmidw.v", 0x0800u },
        { "galmidw.w", 0x1000u },
        { "galmidw.y", 0x1800u },
        { "7l",        0x2000u },
    };
    for (int i = 0; i < 5; i++) {
        if (!load_rom_exact(rom_dir, k_roms[i].name, &g_rom_backup[k_roms[i].off], 0x0800u)) {
            return 0;
        }
    }
    if (!galaxian_video_load_roms(&g_video, rom_dir)) {
        return 0;
    }
    galaxian_audio_bind(&g_audio);
    return 1;
}

static void galaxian_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    z80_reset(cpu);

    galaxian_hw_init(&g_hw);
    galaxian_apply_config(cfg);
    galaxian_video_reset(&g_video);
    galaxian_audio_bind(&g_audio);
    galaxian_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    galaxian_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void galaxian_set_inputs(const GameInputs *in) {
    /* ALL inputs are ACTIVE-HIGH (galaxian.cpp:3098-3136) */
    uint8_t in0 = g_hw.dsw_in0;
    uint8_t in1 = g_hw.dsw_in1;
    uint8_t in2 = g_hw.dsw_in2;

    if (in) {
        if (in->coin && !g_hw.coin_prev) {
            g_hw.coin_pulse = 3u;
        }
        g_hw.coin_prev = in->coin ? 1u : 0u;
        if (g_hw.coin_pulse > 0u) {
            in0 |= 0x01u;
            g_hw.coin_pulse--;
        }
        if (in->left)  in0 |= 0x04u;
        if (in->right) in0 |= 0x08u;
        if (in->jump)  in0 |= 0x10u; /* Fire */

        if (in->start1) in1 |= 0x01u;
        if (in->start2) in1 |= 0x02u;
    }

    g_hw.in0 = in0;
    g_hw.in1 = in1;
    g_hw.in2 = in2;
}

static void galaxian_on_vblank(Z80CPU *cpu) {
    galaxian_video_advance_stars(&g_video, g_hw.flip_x);
    if (g_hw.nmi_enable) {
        cpu->nmi_pending = 1u;
        g_hw.nmi_count++;
    }
}

static void galaxian_render_frame(const Z80CPU *cpu) {
    galaxian_video_render(&g_video, cpu->mem, g_hw.stars_enable, g_hw.flip_x, g_hw.flip_y);
}

static const uint32_t *galaxian_get_framebuffer(void) {
    return galaxian_video_framebuffer(&g_video);
}

static int galaxian_save_ppm(const char *path) {
    return galaxian_video_save_ppm(&g_video, path);
}

static size_t galaxian_state_size(void) {
    return sizeof(GalaxianStateBlob);
}

static int galaxian_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(GalaxianStateBlob)) {
        return 0;
    }
    GalaxianStateBlob *st = (GalaxianStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->work_ram, &g_last_cpu->mem[0x4000], sizeof(st->work_ram));
    memcpy(st->videoram, &g_last_cpu->mem[0x5000], sizeof(st->videoram));
    memcpy(st->objram,   &g_last_cpu->mem[0x5800], sizeof(st->objram));
    st->star_origin = g_video.star_origin;
    st->hw = g_hw;
    st->hw.audio = NULL;
    galaxian_audio_save(&g_audio, &st->audio);
    return 1;
}

static int galaxian_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(GalaxianStateBlob)) {
        return 0;
    }
    const GalaxianStateBlob *st = (const GalaxianStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    memcpy(&cpu->mem[0x4000], st->work_ram, sizeof(st->work_ram));
    memcpy(&cpu->mem[0x5000], st->videoram, sizeof(st->videoram));
    memcpy(&cpu->mem[0x5800], st->objram,   sizeof(st->objram));
    g_video.star_origin = st->star_origin;
    g_hw = st->hw;
    g_hw.coin_prev  = 0u;
    g_hw.coin_pulse = 0u;
    galaxian_apply_config(cfg);
    galaxian_audio_bind(&g_audio);
    galaxian_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    galaxian_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void galaxian_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("nmi=%llu stars=%u | snd_wr=%llu peak=%d",
           (unsigned long long)g_hw.nmi_count,
           (unsigned)g_hw.stars_enable,
           (unsigned long long)g_audio.reg_writes,
           (int)g_audio.peak_sample);
}

static const GameDriver g_galaxian_driver = {
    .id                  = "galaxian",
    .title               = "Galaxian (Namco set 1)",
    .default_cfg         = "games/galaxian/galaxian.cfg",
    .default_rom_dir     = "rom/galaxian",
    .default_missing     = "faltantes_galaxian.txt",
    .default_quicksave   = "quicksave_galaxian.bin",
    .default_shot        = "screenshot_galaxian.ppm",
    .fb_w                = GALAXIAN_FB_W,
    .fb_h                = GALAXIAN_FB_H,
    .target_hz           = GALAXIAN_TARGET_HZ,
    .cycles_per_frame    = GALAXIAN_CYCLES_PER_FRAME,
    .state_magic         = GALAXIAN_STATE_MAGIC,
    .state_version       = GALAXIAN_STATE_VERSION,
    .load_roms           = galaxian_load_roms,
    .reset               = galaxian_reset,
    .apply_config        = galaxian_apply_config,
    .set_inputs          = galaxian_set_inputs,
    .on_vblank           = galaxian_on_vblank,
    .audio_open          = galaxian_audio_open,
    .audio_close         = galaxian_audio_close,
    .audio_set_muted     = galaxian_audio_set_muted,
    .audio_is_muted      = galaxian_audio_is_muted,
    .audio_clear_buffers = galaxian_audio_clear_buffers,
    .audio_catchup       = galaxian_audio_catchup,
    .audio_submit        = galaxian_audio_submit,
    .audio_set_speed     = galaxian_audio_set_speed,
    .render_frame        = galaxian_render_frame,
    .get_framebuffer     = galaxian_get_framebuffer,
    .save_ppm            = galaxian_save_ppm,
    .state_size          = galaxian_state_size,
    .save_state          = galaxian_save_state,
    .load_state          = galaxian_load_state,
    .print_test_stats    = galaxian_print_test_stats,
    .num_buttons         = 1,
    .btn1_label          = "Fire",
    .has_difficulty      = 0,
};

const GameDriver *game_get_driver(void) {
    return &g_galaxian_driver;
}

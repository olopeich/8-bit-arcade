#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Green Beret (Konami GX577) timing from MAME src/mame/konami/gberet.cpp:
 *   XTAL   = 18.432 MHz, Z80 = XTAL / 6 = 3.072 MHz
 *   PIXEL  = XTAL / 3 = 6.144 MHz, HTOTAL = 384, VTOTAL = 264 -> 60.6060606 Hz
 *   50,688 Z80 cycles/frame
 */
#define GBERET_TARGET_HZ     (18432000.0 / (3.0 * 384.0 * 264.0))
#define GBERET_STATE_MAGIC   0x54534247u /* "GBST" little-endian */
#define GBERET_STATE_VERSION 1u

typedef struct {
    uint8_t         ram[0x2000]; /* 0xC000..0xDFFF (colorram, videoram, spriteram2, spriteram, work RAM) */
    GberetHW        hw;
    GberetAudioSave audio;
} GberetStateBlob;

static uint8_t     g_rom_backup[0xC000]; /* 48 KB linear Z80 ROM */
static GberetHW    g_hw;
static GberetVideo g_video;
static GberetAudio g_audio;
static Z80CPU     *g_last_cpu = NULL;

static uint8_t gberet_dsw1_from_cfg(const DkongConfig *cfg) {
    /* Konami coinage (konamipt.h:330-364): default 1C_1C = 0x0F per nibble */
    uint8_t c = 0x0Fu;
    if (cfg) {
        switch (cfg->coinage) {
            case 0:  c = 0x0Fu; break; /* 1C_1C */
            case 1:  c = 0x08u; break; /* 2C_1C */
            case 2:  c = 0x05u; break; /* 3C_1C */
            case 3:  c = 0x02u; break; /* 4C_1C */
            case 4:  c = 0x05u; break; /* 5C_1C (fallback 3C_1C on Konami table) */
            case 5:  c = 0x0Eu; break; /* 1C_2C */
            case 6:  c = 0x0Du; break; /* 1C_3C */
            case 7:  c = 0x0Cu; break; /* 1C_4C */
            default: c = 0x0Fu; break;
        }
    }
    return (uint8_t)(c | (c << 4));
}

static uint8_t gberet_dsw2_from_cfg(const DkongConfig *cfg) {
    /* DSW2 (0xF200 read, MAME gberet.cpp:642-663):
     *   bit 0-1: Lives (3=2, 2=3, 1=5, 0=7)
     *   bit 2:   Cabinet (0=Upright, 1=Cocktail)
     *   bit 3-4: Bonus (3=30K/70K, 2=40K/80K, 1=50K/100K, 0=50K/200K)
     *   bit 5-6: Difficulty (3=Easy, 2=Normal, 1=Difficult, 0=Very Difficult)
     *   bit 7:   Demo Sounds (0=On, 1=Off)
     */
    if (!cfg) {
        return 0x4Au; /* 3 lives, upright, 50K/100K, normal, demo sounds ON */
    }
    uint8_t v = 0x00u; /* demo sounds ON */
    switch (cfg->lives) {
        case 3:  v |= 0x02u; break; /* 3 lives */
        case 4:  v |= 0x01u; break; /* 5 lives */
        case 5:  v |= 0x01u; break; /* 5 lives */
        case 6:  v |= 0x00u; break; /* 7 lives */
        default: v |= 0x02u; break;
    }
    if (cfg->cabinet == 0) {
        v |= 0x04u; /* Cocktail */
    }
    switch (cfg->bonus) {
        case 7000:  v |= 0x18u; break; /* 30K, 70K */
        case 10000: v |= 0x10u; break; /* 40K, 80K */
        case 15000: v |= 0x08u; break; /* 50K, 100K */
        case 20000: v |= 0x00u; break; /* 50K, 200K */
        default:    v |= 0x08u; break;
    }
    switch (cfg->difficulty) {
        case 0:  v |= 0x60u; break; /* Easy */
        case 1:  v |= 0x40u; break; /* Normal */
        case 2:  v |= 0x20u; break; /* Difficult */
        case 3:  v |= 0x00u; break; /* Very Difficult */
        default: v |= 0x40u; break;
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

static int gberet_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "577l03.10c", &g_rom_backup[0x0000], 0x4000)) return 0;
    if (!load_rom_exact(rom_dir, "577l02.8c",  &g_rom_backup[0x4000], 0x4000)) return 0;
    if (!load_rom_exact(rom_dir, "577l01.7c",  &g_rom_backup[0x8000], 0x4000)) return 0;

    if (!gberet_video_load_roms(&g_video, rom_dir)) {
        return 0;
    }
    gberet_audio_init(&g_audio);
    return 1;
}

static void gberet_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    z80_reset(cpu);

    gberet_hw_init(&g_hw);
    g_hw.dsw1 = gberet_dsw1_from_cfg(cfg);
    g_hw.dsw2 = gberet_dsw2_from_cfg(cfg);
    g_hw.dsw3 = 0x0Fu; /* flip off, single upright controls */
    gberet_audio_reset(&g_audio, 0);
    g_hw.audio = &g_audio;

    gberet_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void gberet_apply_config(const DkongConfig *cfg) {
    g_hw.dsw1 = gberet_dsw1_from_cfg(cfg);
    g_hw.dsw2 = gberet_dsw2_from_cfg(cfg);
}

static void gberet_set_inputs(const GameInputs *in) {
    /* Active-low inputs matching MAME konamipt.h:32-40, 97-99, 299-310 */
    uint8_t p1 = 0xFFu;
    uint8_t sys = 0xFFu;

    if (in->left)    p1 &= (uint8_t)~0x01u;
    if (in->right)   p1 &= (uint8_t)~0x02u;
    if (in->up)      p1 &= (uint8_t)~0x04u; /* Jump */
    if (in->down)    p1 &= (uint8_t)~0x08u; /* Crouch */
    if (in->jump)    p1 &= (uint8_t)~0x10u; /* Button 1: Knife / Attack */
    if (in->button2) p1 &= (uint8_t)~0x20u; /* Button 2: Special Weapon */

    /* Rising-edge 3-frame coin pulse */
    if (in->coin && !g_hw.coin_prev) {
        g_hw.coin_pulse = 3u;
    }
    g_hw.coin_prev = in->coin ? 1u : 0u;
    if (g_hw.coin_pulse > 0u) {
        sys &= (uint8_t)~0x01u;
        g_hw.coin_pulse--;
    }

    if (in->start1) sys &= (uint8_t)~0x08u;
    if (in->start2) sys &= (uint8_t)~0x10u;

    g_hw.p1 = p1;
    g_hw.p2 = 0xFFu;
    g_hw.sys = sys;
}

static void gberet_run_frame(Z80CPU *cpu, uint64_t target_cycles) {
    gberet_hw_step_frame(cpu, &g_hw, target_cycles);
}

static void gberet_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* Interrupts driven by K005849 scanline timer in gberet_hw_step_frame */
}

static int  gberet_audio_open(void)            { return gberet_audio_open_waveout(&g_audio); }
static void gberet_audio_close(void)           { gberet_audio_close_waveout(&g_audio); }
static void gberet_audio_set_muted(int m)      { g_audio.muted = m ? 1 : 0; }
static int  gberet_audio_is_muted(void)        { return g_audio.muted; }
static void gberet_audio_clear_bufs(void)      { gberet_audio_clear_buffers(&g_audio); }
static void gberet_audio_catchup_cb(uint64_t c){ gberet_audio_catchup(&g_audio, c); }
static void gberet_audio_submit_cb(void)       { gberet_audio_submit(&g_audio); }
static void gberet_audio_set_speed(double r)   { g_audio.speed_ratio = (r >= 0.85 && r <= 1.15) ? r : 1.0; }

static void gberet_render_frame(const Z80CPU *cpu) {
    gberet_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *gberet_get_framebuffer(void) {
    return g_video.fb;
}

static int gberet_save_ppm(const char *path) {
    return gberet_video_save_ppm(&g_video, path);
}

static size_t gberet_state_size(void) {
    return sizeof(GberetStateBlob);
}

static int gberet_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(GberetStateBlob)) {
        return 0;
    }
    GberetStateBlob *st = (GberetStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, &g_last_cpu->mem[0xC000], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    gberet_audio_save(&g_audio, &st->audio);
    return 1;
}

static int gberet_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                             const void *src, size_t size) {
    if (size != sizeof(GberetStateBlob)) {
        return 0;
    }
    const GberetStateBlob *st = (const GberetStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    memcpy(&cpu->mem[0xC000], st->ram, sizeof(st->ram));

    g_hw = st->hw;
    g_hw.dsw1 = gberet_dsw1_from_cfg(cfg);
    g_hw.dsw2 = gberet_dsw2_from_cfg(cfg);
    g_hw.dsw3 = 0x0Fu;
    g_hw.p1 = 0xFFu;
    g_hw.p2 = 0xFFu;
    g_hw.sys = 0xFFu;
    g_hw.coin_prev = 0u;
    g_hw.coin_pulse = 0u;
    gberet_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    gberet_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void gberet_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("nmi=%llu irq=%llu | sn_wr=%llu peak=%d",
           (unsigned long long)g_hw.nmi_count,
           (unsigned long long)g_hw.irq_count,
           (unsigned long long)g_hw.sound_writes,
           (int)g_audio.peak_sample);
}

static const GameDriver g_gberet_driver = {
    .id                  = "gberet",
    .title               = "Green Beret (Konami GX577)",
    .default_cfg         = "games/gberet/gberet.cfg",
    .default_rom_dir     = "rom/gberet",
    .default_missing     = "faltantes_gberet.txt",
    .default_quicksave   = "quicksave_gberet.bin",
    .default_shot        = "screenshot_gberet.ppm",
    .fb_w                = GBERET_FB_W,
    .fb_h                = GBERET_FB_H,
    .target_hz           = GBERET_TARGET_HZ,
    .cycles_per_frame    = GBERET_CYCLES_PER_FRAME,
    .state_magic         = GBERET_STATE_MAGIC,
    .state_version       = GBERET_STATE_VERSION,
    .load_roms           = gberet_load_roms,
    .reset               = gberet_reset,
    .apply_config        = gberet_apply_config,
    .set_inputs          = gberet_set_inputs,
    .on_vblank           = gberet_on_vblank,
    .audio_open          = gberet_audio_open,
    .audio_close         = gberet_audio_close,
    .audio_set_muted     = gberet_audio_set_muted,
    .audio_is_muted      = gberet_audio_is_muted,
    .audio_clear_buffers = gberet_audio_clear_bufs,
    .audio_catchup       = gberet_audio_catchup_cb,
    .audio_submit        = gberet_audio_submit_cb,
    .audio_set_speed     = gberet_audio_set_speed,
    .render_frame        = gberet_render_frame,
    .get_framebuffer     = gberet_get_framebuffer,
    .save_ppm            = gberet_save_ppm,
    .state_size          = gberet_state_size,
    .save_state          = gberet_save_state,
    .load_state          = gberet_load_state,
    .print_test_stats    = gberet_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "KNIFE / ATTACK",
    .btn2_label          = "SPECIAL WEAPON",
    .has_difficulty      = 1,
    .run_frame_z80       = gberet_run_frame,
};

const GameDriver *game_get_driver(void) {
    return &g_gberet_driver;
}

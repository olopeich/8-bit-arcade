#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Rally-X timing from MAME src/mame/namco/rallyx.cpp:200, 823, 842:
 *   MASTER_CLOCK = 18.432 MHz
 *   Z80          = MASTER_CLOCK / 6 = 3.072 MHz
 *   Pixel clock  = MASTER_CLOCK / 3 = 6.144 MHz, HTOTAL=384, VTOTAL=264 -> 60.60606 Hz
 *   50,688 Z80 cycles/frame
 */
#define RALLYX_CYCLES_PER_FRAME 50688u
#define RALLYX_TARGET_HZ        (18432000.0 / (3.0 * 384.0 * 264.0))

#define RALLYX_STATE_MAGIC   0x54535852u /* "RXST" little-endian */
#define RALLYX_STATE_VERSION 1u

typedef struct {
    uint8_t         vram[0x1000]; /* 0x8000..0x8FFF */
    uint8_t         wram[0x0800]; /* 0x9800..0x9FFF */
    RallyxHWState   hw;
    RallyxAudioSave audio;
} RallyxStateBlob;

static uint8_t     g_rom[0x4000]; /* 16 KB Z80 ROM (0x0000..0x3FFF) */
static RallyxHW    g_hw;
static RallyxVideo g_video;
static RallyxAudio g_audio;
static Z80CPU     *g_last_cpu = NULL;

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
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

static uint8_t rx_dsw_from_cfg(const DkongConfig *cfg) {
    /* MAME rallyx.cpp:344-370:
     *   0xC0 Coinage (0xC0=1C/1C, 0x40=2C/1C, 0x80=1C/2C, 0x00=Free Play)
     *   0x38 Cars/Difficulty (0x08=3 Easy, 0x20=3 Med, 0x38=3 Hard, 0x00=2 Easy, ...)
     *   0x06 Bonus (0x02=15k/20k, 0x04=30k/40k, 0x06=40k/60k)
     *   0x01 Service/Test (1=Off)
     */
    uint8_t coin  = 0xC0u;
    uint8_t diff  = 0x08u; /* 3 Cars, Easy */
    uint8_t bonus = 0x02u;

    if (cfg) {
        switch (cfg->coinage) {
            case 0: coin = 0xC0u; break; /* 1C/1C */
            case 1: coin = 0x40u; break; /* 2C/1C */
            case 5: coin = 0x80u; break; /* 1C/2C */
            default: coin = 0xC0u; break;
        }
        int d = cfg->difficulty;
        if (cfg->lives <= 2) {
            diff = (d >= 2) ? 0x28u : 0x10u; /* 1 Car */
        } else if (cfg->lives == 4) {
            diff = (d == 0) ? 0x00u : (d == 1 ? 0x18u : 0x30u); /* 2 Cars */
        } else {
            diff = (d == 0) ? 0x08u : (d == 1 ? 0x20u : 0x38u); /* 3 Cars */
        }
        switch (cfg->bonus) {
            case 7000:  bonus = 0x02u; break;
            case 10000: bonus = 0x04u; break;
            case 15000:
            case 20000: bonus = 0x06u; break;
            default:    bonus = 0x02u; break;
        }
    }
    return (uint8_t)(coin | diff | bonus | 0x01u);
}

static int rx_load_roms(const char *rom_dir) {
    if (!load_exact(rom_dir, "1b",         &g_rom[0x0000], 0x1000) ||
        !load_exact(rom_dir, "rallyxn.1e", &g_rom[0x1000], 0x1000) ||
        !load_exact(rom_dir, "rallyxn.1h", &g_rom[0x2000], 0x1000) ||
        !load_exact(rom_dir, "rallyxn.1k", &g_rom[0x3000], 0x1000)) {
        return 0;
    }
    rallyx_audio_bind(&g_audio);
    if (!rallyx_audio_load_roms(&g_audio, rom_dir)) {
        return 0;
    }
    return rallyx_video_load_roms(&g_video, rom_dir);
}

static void rx_apply_config(const DkongConfig *cfg) {
    g_hw.dsw = rx_dsw_from_cfg(cfg);
    if (cfg && cfg->cabinet == 0) {
        g_hw.p2_in &= (uint8_t)~0x01u; /* Cocktail */
    } else {
        g_hw.p2_in |= 0x01u; /* Upright */
    }
}

static void rx_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu, 0, sizeof(*cpu));
    memcpy(&cpu->mem[0x0000], g_rom, sizeof(g_rom));

    rallyx_hw_reset(&g_hw);
    rallyx_audio_bind(&g_audio);
    rallyx_audio_reset(&g_audio, 0);
    g_hw.audio = &g_audio;
    rx_apply_config(cfg);
    rallyx_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    z80_reset(cpu);
}

static void rx_set_inputs(const GameInputs *in) {
    /* MAME rallyx.cpp:321-342 (active-LOW) */
    uint8_t p1 = 0xFFu;
    if (in->jump)   p1 &= (uint8_t)~0x02u; /* Smoke Screen */
    if (in->left)   p1 &= (uint8_t)~0x04u;
    if (in->right)  p1 &= (uint8_t)~0x08u;
    if (in->down)   p1 &= (uint8_t)~0x10u;
    if (in->up)     p1 &= (uint8_t)~0x20u;
    if (in->start1) p1 &= (uint8_t)~0x40u;
    if (in->coin)   p1 &= (uint8_t)~0x80u;

    uint8_t p2 = (uint8_t)(0xFEu | (g_hw.p2_in & 0x01u));
    if (in->start2) p2 &= (uint8_t)~0x40u;

    g_hw.p1_in = p1;
    g_hw.p2_in = p2;
}

static void rx_on_vblank(Z80CPU *cpu) {
    rallyx_hw_on_vblank(cpu, &g_hw);
}

static void rx_render_frame(const Z80CPU *cpu) {
    rallyx_video_render(&g_video, cpu->mem, &g_hw);
}

static const uint32_t *rx_get_framebuffer(void) {
    return g_video.fb;
}

static int rx_save_ppm(const char *path) {
    return rallyx_video_save_ppm(&g_video, path);
}

static size_t rx_state_size(void) {
    return sizeof(RallyxStateBlob);
}

static int rx_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(RallyxStateBlob)) {
        return 0;
    }
    RallyxStateBlob *st = (RallyxStateBlob *)dst;
    memcpy(st->vram, &g_last_cpu->mem[0x8000], sizeof(st->vram));
    memcpy(st->wram, &g_last_cpu->mem[0x9800], sizeof(st->wram));
    st->hw = g_hw.state;
    rallyx_audio_save(&g_audio, &st->audio);
    return 1;
}

static int rx_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                         const void *src, size_t size) {
    if (size != sizeof(RallyxStateBlob)) {
        return 0;
    }
    const RallyxStateBlob *st = (const RallyxStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0000], g_rom,    sizeof(g_rom));
    memcpy(&cpu->mem[0x8000], st->vram, sizeof(st->vram));
    memcpy(&cpu->mem[0x9800], st->wram, sizeof(st->wram));

    g_hw.state = st->hw;
    g_hw.p1_in = 0xFFu;
    g_hw.p2_in = 0xFFu;
    rx_apply_config(cfg);
    rallyx_audio_bind(&g_audio);
    rallyx_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    rallyx_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void rx_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu wsg_wr=%llu bang=%llu peak=%d",
           (unsigned long long)g_hw.state.irq_count,
           (unsigned long long)g_hw.state.wsg_writes,
           (unsigned long long)g_audio.bang.bang_triggers,
           (int)g_audio.peak_sample);
}

static const GameDriver g_rallyx_driver = {
    .id                  = "rallyx",
    .title               = "Rally-X (Namco)",
    .default_cfg         = "games/rallyx/rallyx.cfg",
    .default_rom_dir     = "rom/rallyx",
    .default_missing     = "faltantes_rallyx.txt",
    .default_quicksave   = "quicksave_rallyx.bin",
    .default_shot        = "screenshot_rallyx.ppm",
    .fb_w                = RALLYX_FB_W,
    .fb_h                = RALLYX_FB_H,
    .target_hz           = RALLYX_TARGET_HZ,
    .cycles_per_frame    = RALLYX_CYCLES_PER_FRAME,
    .state_magic         = RALLYX_STATE_MAGIC,
    .state_version       = RALLYX_STATE_VERSION,
    .load_roms           = rx_load_roms,
    .apply_config        = rx_apply_config,
    .set_inputs          = rx_set_inputs,
    .audio_open          = rallyx_audio_open,
    .audio_close         = rallyx_audio_close,
    .audio_set_muted     = rallyx_audio_set_muted,
    .audio_is_muted      = rallyx_audio_is_muted,
    .audio_clear_buffers = rallyx_audio_clear_buffers,
    .audio_catchup       = rallyx_audio_catchup,
    .audio_submit        = rallyx_audio_submit,
    .audio_set_speed     = rallyx_audio_set_speed,
    .get_framebuffer     = rx_get_framebuffer,
    .save_ppm            = rx_save_ppm,
    .state_size          = rx_state_size,
    .save_state          = rx_save_state,
    .print_test_stats    = rx_print_test_stats,
    .num_buttons         = 1,
    .btn1_label          = "Smoke Screen",
    .has_difficulty      = 1,
    .reset               = rx_reset,
    .on_vblank           = rx_on_vblank,
    .render_frame        = rx_render_frame,
    .load_state          = rx_load_state,
};

const GameDriver *game_get_driver(void) {
    return &g_rallyx_driver;
}

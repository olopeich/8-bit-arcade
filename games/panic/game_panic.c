#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "z80_gen.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Space Panic (Universal 1980) timing from MAME cosmic.cpp:
 *   XTAL  = 10.816 MHz, Z80 = XTAL / 6 = 1.8026667 MHz
 *   PIXEL = XTAL / 2 = 5.408 MHz
 *   HTOTAL = 44 * 8 = 352, VTOTAL = 32 * 8 + 6 = 262
 *   Refresh = 5,408,000 / (352 * 262) = 58.6388677 Hz
 *   30,741.33 Z80 cycles/frame
 */
#define PANIC_CYCLES_PER_FRAME 30741u
#define PANIC_TARGET_HZ        (10816000.0 / (2.0 * 352.0 * 262.0))

#define PANIC_STATE_MAGIC      0x434E4150u /* "PANC" little-endian */
#define PANIC_STATE_VERSION    1u

typedef struct {
    uint8_t        vram[0x2000]; /* 0x4000..0x5FFF bitmap + work RAM + stack + TCBs */
    PanicHW        hw;
    PanicAudioSave audio;
} PanicStateBlob;

static uint8_t     g_rom_backup[0x3800]; /* 14 KB Z80 ROM */
static PanicHW     g_hw;
static PanicVideo  g_video;
static PanicAudio  g_audio;
static Z80CPU     *g_last_cpu = NULL;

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

static void panic_apply_config(const DkongConfig *cfg) {
    /* MAME cosmic.cpp:361-388 DSW (0x6802):
     *   Bits 0..2: Coin A (0x00=1C/1C, 0x05=2C/3C, 0x01=1C/2C, 0x02=1C/3C, 0x03=1C/4C, 0x04=1C/5C)
     *   Bit 3:     Cabinet (0x00=Upright, 0x08=Cocktail)
     *   Bit 4:     Bonus   (0x00=3000, 0x10=5000)
     *   Bit 5:     Lives   (0x00=3, 0x20=4)
     *   Bits 6..7: Coin B  (0x40=1C/1C)
     */
    uint8_t dsw = 0x40u; /* Coin B = 1C/1C */
    if (cfg) {
        static const uint8_t k_coin_a[8] = {
            0x00u, /* 1C/1C */
            0x00u, /* 2C/1C not available in Coin A -> 1C/1C */
            0x00u,
            0x00u,
            0x00u,
            0x01u, /* 1C/2C */
            0x02u, /* 1C/3C */
            0x03u, /* 1C/4C */
        };
        int ci = cfg->coinage;
        if (ci < 0) ci = 0;
        if (ci > 7) ci = 7;
        dsw |= k_coin_a[ci];

        if (!cfg->cabinet) {
            dsw |= 0x08u; /* Cocktail */
        }
        if (cfg->bonus >= 5000) {
            dsw |= 0x10u; /* 5000 */
        }
        if (cfg->lives >= 4) {
            dsw |= 0x20u; /* 4 lives */
        }
    }
    g_hw.dsw = dsw;
}

static int panic_load_roms(const char *rom_dir) {
    static const struct { const char *name; uint32_t off; } k_roms[7] = {
        { "spe1",       0x0000u },
        { "spe2",       0x0800u },
        { "spe3",       0x1000u },
        { "spe4",       0x1800u },
        { "spcpanic.5", 0x2000u },
        { "spcpanic.6", 0x2800u },
        { "spe7",       0x3000u },
    };
    for (int i = 0; i < 7; i++) {
        if (!load_rom_exact(rom_dir, k_roms[i].name, &g_rom_backup[k_roms[i].off], 0x0800u)) {
            return 0;
        }
    }
    if (!panic_video_load_roms(&g_video, rom_dir)) {
        return 0;
    }
    panic_audio_bind(&g_audio);
    return 1;
}

static void panic_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    z80_reset(cpu);

    panic_hw_init(&g_hw);
    panic_apply_config(cfg);
    panic_video_reset(&g_video);
    panic_audio_bind(&g_audio);
    panic_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    panic_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void panic_set_inputs(const GameInputs *in) {
    /* ALL inputs are active-LOW (cosmic.cpp:339-396) */
    uint8_t p1  = 0xFFu;
    uint8_t p2  = 0xFFu;
    uint8_t sys = 0xFFu;

    if (in) {
        if (in->jump)    p1 &= (uint8_t)~0x01u; /* Button 1: Dig */
        if (in->right)   p1 &= (uint8_t)~0x02u;
        if (in->left)    p1 &= (uint8_t)~0x04u;
        if (in->down)    p1 &= (uint8_t)~0x08u;
        if (in->up)      p1 &= (uint8_t)~0x10u;
        if (in->button2) p1 &= (uint8_t)~0x80u; /* Button 2: Fill */

        if (in->start1) sys &= (uint8_t)~0x01u;
        if (in->start2) sys &= (uint8_t)~0x02u;

        if (in->coin && !g_hw.coin_prev) {
            g_hw.coin_pulse = 3u;
            if (g_last_cpu) {
                panic_audio_trigger_coin(&g_audio, g_last_cpu->cycles);
            }
        }
        g_hw.coin_prev = in->coin ? 1u : 0u;
        if (g_hw.coin_pulse > 0u) {
            sys &= (uint8_t)~0x40u; /* Coin 1 */
            g_hw.coin_pulse--;
        }
    }

    g_hw.p1     = p1;
    g_hw.p2     = p2;
    g_hw.system = sys;
}

static void panic_run_frame_z80(Z80CPU *cpu, uint64_t target_cycles) {
    uint64_t start = cpu->cycles;
    if (target_cycles <= start) {
        return;
    }
    uint64_t len = target_cycles - start;
    uint64_t mid = start + (len * 224u) / 262u;

    /* Scanline 0: IM 0 vector 0xCF -> RST 0x08 */
    cpu->irq_vec = 0x0008u;
    cpu->irq_pending = 1u;
    g_hw.irq0_count++;
    game_z80_run(cpu, mid);
    if (cpu->stop) {
        return;
    }

    /* Scanline 224: IM 0 vector 0xD7 -> RST 0x10 */
    cpu->irq_vec = 0x0010u;
    cpu->irq_pending = 1u;
    g_hw.irq1_count++;
    game_z80_run(cpu, target_cycles);
}

static void panic_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* Both IRQs are driven by panic_run_frame_z80 */
}

static void panic_render_frame(const Z80CPU *cpu) {
    panic_video_render(&g_video, cpu->mem, g_hw.spriteram, g_hw.color_regs, g_hw.flip_screen);
}

static const uint32_t *panic_get_framebuffer(void) {
    return panic_video_framebuffer(&g_video);
}

static int panic_save_ppm(const char *path) {
    return panic_video_save_ppm(&g_video, path);
}

static size_t panic_state_size(void) {
    return sizeof(PanicStateBlob);
}

static int panic_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(PanicStateBlob)) {
        return 0;
    }
    PanicStateBlob *st = (PanicStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->vram, &g_last_cpu->mem[0x4000], sizeof(st->vram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    panic_audio_save(&g_audio, &st->audio);
    return 1;
}

static int panic_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                            const void *src, size_t size) {
    if (size != sizeof(PanicStateBlob)) {
        return 0;
    }
    const PanicStateBlob *st = (const PanicStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    memcpy(&cpu->mem[0x4000], st->vram, sizeof(st->vram));
    g_hw = st->hw;
    g_hw.coin_prev  = 0u;
    g_hw.coin_pulse = 0u;
    panic_apply_config(cfg);
    panic_audio_bind(&g_audio);
    panic_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    panic_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void panic_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq0=%llu irq1=%llu flip=%u creg=%u%u%u | snd_wr=%llu dac_wr=%llu peak=%d",
           (unsigned long long)g_hw.irq0_count,
           (unsigned long long)g_hw.irq1_count,
           (unsigned)g_hw.flip_screen,
           (unsigned)g_hw.color_regs[0],
           (unsigned)g_hw.color_regs[1],
           (unsigned)g_hw.color_regs[2],
           (unsigned long long)g_audio.reg_writes,
           (unsigned long long)g_audio.dac_writes,
           (int)g_audio.peak_sample);
}

static const GameDriver g_panic_driver = {
    .id                  = "panic",
    .title               = "Space Panic (version E)",
    .default_cfg         = "games/panic/panic.cfg",
    .default_rom_dir     = "rom/panic",
    .default_missing     = "faltantes_panic.txt",
    .default_quicksave   = "quicksave_panic.bin",
    .default_shot        = "screenshot_panic.ppm",
    .fb_w                = PANIC_FB_W,
    .fb_h                = PANIC_FB_H,
    .target_hz           = PANIC_TARGET_HZ,
    .cycles_per_frame    = PANIC_CYCLES_PER_FRAME,
    .state_magic         = PANIC_STATE_MAGIC,
    .state_version       = PANIC_STATE_VERSION,
    .load_roms           = panic_load_roms,
    .reset               = panic_reset,
    .apply_config        = panic_apply_config,
    .set_inputs          = panic_set_inputs,
    .on_vblank           = panic_on_vblank,
    .audio_open          = panic_audio_open,
    .audio_close         = panic_audio_close,
    .audio_set_muted     = panic_audio_set_muted,
    .audio_is_muted      = panic_audio_is_muted,
    .audio_clear_buffers = panic_audio_clear_buffers,
    .audio_catchup       = panic_audio_catchup,
    .audio_submit        = panic_audio_submit,
    .audio_set_speed     = panic_audio_set_speed,
    .render_frame        = panic_render_frame,
    .get_framebuffer     = panic_get_framebuffer,
    .save_ppm            = panic_save_ppm,
    .state_size          = panic_state_size,
    .save_state          = panic_save_state,
    .load_state          = panic_load_state,
    .print_test_stats    = panic_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "Dig",
    .btn2_label          = "Fill",
    .has_difficulty      = 0,
    .run_frame_z80       = panic_run_frame_z80,
};

const GameDriver *game_get_driver(void) {
    return &g_panic_driver;
}

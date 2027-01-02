#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Konami (scramble) timing from MAME galaxian.cpp:
 *   Main Z80 = 18,432,000 / 6 = 3,072,000 Hz
 *   Screen   = 18,432,000 / 3 / (384 * 264) = 60.606061 Hz -> 50,688 cyc/frame
 */
#define SCRAMBLE_CPU_HZ           (18432000.0 / 6.0)
#define SCRAMBLE_TARGET_HZ        ((18432000.0 / 3.0) / (384.0 * 264.0))
#define SCRAMBLE_CYCLES_PER_FRAME 50688u
#define SCRAMBLE_STATE_MAGIC      0x4D524353u /* "SCRM" little-endian */
#define SCRAMBLE_STATE_VERSION    1u

typedef struct {
    uint8_t           ram_4000[0x0800];
    uint8_t           vram_4800[0x0400];
    uint8_t           objram_5000[0x0100];
    uint32_t          star_origin;
    ScrambleHW        hw;
    ScrambleAudioSave audio;
} ScrambleStateBlob;

static uint8_t       g_main_rom[0x4000];
static ScrambleHW    g_hw;
static ScrambleVideo g_video;
static ScrambleAudio g_audio;
static Z80CPU       *g_last_cpu = NULL;

static void scramble_apply_dips(const DkongConfig *cfg) {
    /* INPUT_PORTS_START( scramble ) (MAME galaxian.cpp:5865-5906):
     *   IN1 bits 0-1: Lives (0x00=3, 0x01=4, 0x02=5, 0x03=255)
     *   IN2 bits 1-2: Coinage (0x00=1/1, 0x02=1/2, 0x04=1/3, 0x06=1/4)
     *   IN2 bit 3:    Cabinet (0x00=Upright, 0x08=Cocktail)
     */
    uint8_t lives = 0x00u;
    uint8_t in2_dips = 0x00u;

    if (cfg) {
        switch (cfg->lives) {
            case 3:  lives = 0x00u; break;
            case 4:  lives = 0x01u; break;
            case 5:
            case 6:  lives = 0x02u; break;
            default: lives = 0x00u; break;
        }
        if (cfg->cabinet == 0) in2_dips |= 0x08u; /* Cocktail */

        switch (cfg->coinage) {
            case 4:  in2_dips |= 0x02u; break; /* 1C/2C */
            case 5:  in2_dips |= 0x04u; break; /* 1C/3C */
            case 6:  in2_dips |= 0x06u; break; /* 1C/4C */
            default: break;                    /* 1C/1C */
        }
    }

    g_hw.dsw_lives = lives;
    g_hw.dsw_in2   = in2_dips;
    g_hw.in1       = (uint8_t)((g_hw.in1 & 0xFCu) | lives);
    g_hw.in2       = (uint8_t)(0xF1u | in2_dips);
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

static int scramble_load_roms(const char *rom_dir) {
    static const char *const k_main[8] = {
        "s1.2d", "s2.2e", "s3.2f", "s4.2h",
        "s5.2j", "s6.2l", "s7.2m", "s8.2p",
    };
    for (int i = 0; i < 8; i++) {
        if (!load_rom_exact(rom_dir, k_main[i], g_main_rom + (size_t)i * 0x0800u, 0x0800u)) {
            return 0;
        }
    }
    if (!scramble_video_load_roms(&g_video, rom_dir)) return 0;
    if (!scramble_audio_load_roms(&g_audio, rom_dir)) return 0;
    return 1;
}

static void scramble_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_main_rom, sizeof(g_main_rom));
    z80_reset(cpu);

    scramble_hw_init(&g_hw);
    scramble_apply_dips(cfg);
    scramble_video_reset(&g_video);
    scramble_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    scramble_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void scramble_set_inputs(const GameInputs *in) {
    /* Active-low inputs matching MAME scramble (galaxian.cpp:5865-5906) */
    uint8_t in0 = 0xFFu;
    uint8_t in1 = (uint8_t)(0xFCu | (g_hw.dsw_lives & 0x03u));
    uint8_t in2 = (uint8_t)(0xF1u | (g_hw.dsw_in2 & 0x0Eu));

    if (in) {
        if (in->button2) in0 &= (uint8_t)~0x02u; /* Bomb */
        if (in->jump)    in0 &= (uint8_t)~0x08u; /* Fire */
        if (in->right)   in0 &= (uint8_t)~0x10u;
        if (in->left)    in0 &= (uint8_t)~0x20u;

        if (in->coin && !g_hw.coin_prev) {
            g_hw.coin_pulse = 3u;
        }
        g_hw.coin_prev = in->coin ? 1u : 0u;
        if (g_hw.coin_pulse > 0u) {
            in0 &= (uint8_t)~0x80u; /* Coin 1 */
            g_hw.coin_pulse--;
        }

        if (in->start2)  in1 &= (uint8_t)~0x40u;
        if (in->start1)  in1 &= (uint8_t)~0x80u;

        if (in->up)      in2 &= (uint8_t)~0x10u;
        if (in->down)    in2 &= (uint8_t)~0x40u;
    }

    g_hw.in0 = in0;
    g_hw.in1 = in1;
    g_hw.in2 = in2;
}

static void scramble_on_vblank(Z80CPU *cpu) {
    scramble_video_advance_stars(&g_video, g_hw.flip_x);
    if (g_hw.irq_enable) {
        cpu->nmi_pending = 1u;
        g_hw.main_nmis++;
    }
}

static void scramble_render_frame(const Z80CPU *cpu) {
    scramble_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *scramble_get_framebuffer(void) {
    return g_video.fb;
}

static int scramble_save_ppm(const char *path) {
    return scramble_video_save_ppm(&g_video, path);
}

static size_t scramble_state_size(void) {
    return sizeof(ScrambleStateBlob);
}

static int scramble_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(ScrambleStateBlob)) return 0;
    ScrambleStateBlob *st = (ScrambleStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram_4000,    &g_last_cpu->mem[0x4000], sizeof(st->ram_4000));
    memcpy(st->vram_4800,   &g_last_cpu->mem[0x4800], sizeof(st->vram_4800));
    memcpy(st->objram_5000, &g_last_cpu->mem[0x5000], sizeof(st->objram_5000));
    st->star_origin = g_video.star_origin;
    st->hw = g_hw;
    st->hw.audio = NULL;
    scramble_audio_save(&g_audio, &st->audio);
    return 1;
}

static int scramble_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(ScrambleStateBlob)) return 0;
    const ScrambleStateBlob *st = (const ScrambleStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_main_rom, sizeof(g_main_rom));
    memcpy(&cpu->mem[0x4000], st->ram_4000,    sizeof(st->ram_4000));
    memcpy(&cpu->mem[0x4800], st->vram_4800,   sizeof(st->vram_4800));
    memcpy(&cpu->mem[0x5000], st->objram_5000, sizeof(st->objram_5000));

    g_video.star_origin = st->star_origin;
    g_hw = st->hw;
    scramble_apply_dips(cfg);
    g_hw.in0 = 0xFFu;
    g_hw.coin_prev = 0u;
    g_hw.coin_pulse = 0u;
    scramble_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    scramble_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void scramble_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("nmi=%llu cmd=%llu | snd_irq=%llu lrd=%llu ay_wr=%llu peak=%d snd_miss=%llu wo=%d",
           (unsigned long long)g_hw.main_nmis,
           (unsigned long long)g_hw.snd_cmds,
           (unsigned long long)g_audio.irq_triggers,
           (unsigned long long)g_audio.latch_reads,
           (unsigned long long)g_audio.ay_writes,
           (int)g_audio.peak_sample,
           (unsigned long long)g_audio.snd_missing,
           scramble_audio_is_open());
}

static const GameDriver g_scramble_driver = {
    .id                  = "scramble",
    .title               = "Scramble (Konami 1981)",
    .default_cfg         = "games/scramble/scramble.cfg",
    .default_rom_dir     = "rom/scramble",
    .default_missing     = "faltantes_scramble.txt",
    .default_quicksave   = "quicksave_scramble.bin",
    .default_shot        = "screenshot_scramble.ppm",
    .fb_w                = SCRAMBLE_FB_W,
    .fb_h                = SCRAMBLE_FB_H,
    .target_hz           = SCRAMBLE_TARGET_HZ,
    .cycles_per_frame    = SCRAMBLE_CYCLES_PER_FRAME,
    .state_magic         = SCRAMBLE_STATE_MAGIC,
    .state_version       = SCRAMBLE_STATE_VERSION,
    .load_roms           = scramble_load_roms,
    .reset               = scramble_reset,
    .apply_config        = scramble_apply_dips,
    .set_inputs          = scramble_set_inputs,
    .on_vblank           = scramble_on_vblank,
    .audio_open          = scramble_audio_open,
    .audio_close         = scramble_audio_close,
    .audio_set_muted     = scramble_audio_set_muted,
    .audio_is_muted      = scramble_audio_is_muted,
    .audio_clear_buffers = scramble_audio_clear_buffers,
    .audio_catchup       = scramble_audio_catchup,
    .audio_submit        = scramble_audio_submit,
    .audio_set_speed     = scramble_audio_set_speed,
    .render_frame        = scramble_render_frame,
    .get_framebuffer     = scramble_get_framebuffer,
    .save_ppm            = scramble_save_ppm,
    .state_size          = scramble_state_size,
    .save_state          = scramble_save_state,
    .load_state          = scramble_load_state,
    .print_test_stats    = scramble_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "Fire",
    .btn2_label          = "Bomb",
    .has_difficulty      = 0,
    .has_overclock       = 0,
};

const GameDriver *game_get_driver(void) {
    return &g_scramble_driver;
}

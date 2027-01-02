#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Konami (frogger) timing from MAME galaxian.cpp:
 *   Main Z80 = 18,432,000 / 6 = 3,072,000 Hz
 *   Screen   = 18,432,000 / 3 / (384 * 264) = 60.606061 Hz -> 50,688 cyc/frame
 */
#define FROGGER_CPU_HZ           (18432000.0 / 6.0)
#define FROGGER_TARGET_HZ        ((18432000.0 / 3.0) / (384.0 * 264.0))
#define FROGGER_CYCLES_PER_FRAME 50688u
#define FROGGER_STATE_MAGIC      0x474F5246u /* "FROG" little-endian */
#define FROGGER_STATE_VERSION    1u

typedef struct {
    uint8_t          ram_8000[0x0800];
    uint8_t          vram_a800[0x0400];
    uint8_t          objram_b000[0x0100];
    FroggerHW        hw;
    FroggerAudioSave audio;
} FroggerStateBlob;

static uint8_t      g_main_rom[0x4000];
static FroggerHW    g_hw;
static FroggerVideo g_video;
static FroggerAudio g_audio;
static Z80CPU      *g_last_cpu = NULL;

static void frogger_apply_dips(const DkongConfig *cfg) {
    /* INPUT_PORTS_START( frogger ) (MAME galaxian.cpp):
     *   IN1 bits 0-1: Lives (0x00=3, 0x01=5, 0x02=7, 0x03=256)
     *   IN2 bits 1-2: Coinage (0x00=1C/1C, 0x02=2C/1C, 0x04=2C/1C B=1/3, 0x06=1C/1C B=1/6)
     *   IN2 bit 3:    Cabinet (0x00=Upright, 0x08=Cocktail)
     */
    uint8_t lives = 0x00u;
    uint8_t in2_dips = 0x00u;

    if (cfg) {
        switch (cfg->lives) {
            case 3:  lives = 0x00u; break;
            case 4:
            case 5:  lives = 0x01u; break;
            case 6:  lives = 0x02u; break;
            default: lives = 0x00u; break;
        }
        if (cfg->cabinet == 0) in2_dips |= 0x08u; /* Cocktail */

        switch (cfg->coinage) {
            case 1:  in2_dips |= 0x02u; break; /* 2C/1C */
            default: break;                    /* 1C/1C */
        }
    }

    g_hw.dsw_lives = lives;
    g_hw.dsw_in2   = in2_dips;
    g_hw.in1       = (uint8_t)((g_hw.in1 & 0xFCu) | lives);
    g_hw.in2       = (uint8_t)(0xF1u | in2_dips);
    g_hw.in3       = 0xFFu;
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

static int frogger_load_roms(const char *rom_dir) {
    memset(g_main_rom, 0xFF, sizeof(g_main_rom));
    if (!load_rom_exact(rom_dir, "frogger.26", g_main_rom + 0x0000, 0x1000)) return 0;
    if (!load_rom_exact(rom_dir, "frogger.27", g_main_rom + 0x1000, 0x1000)) return 0;
    if (!load_rom_exact(rom_dir, "frsm3.7",    g_main_rom + 0x2000, 0x1000)) return 0;
    if (!frogger_video_load_roms(&g_video, rom_dir)) return 0;
    if (!frogger_audio_load_roms(&g_audio, rom_dir)) return 0;
    return 1;
}

static void frogger_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_main_rom, sizeof(g_main_rom));
    z80_reset(cpu);

    frogger_hw_init(&g_hw);
    frogger_apply_dips(cfg);
    frogger_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    frogger_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void frogger_set_inputs(const GameInputs *in) {
    /* Active-low inputs matching MAME frogger (galaxian.cpp) */
    uint8_t in0 = 0xFFu;
    uint8_t in1 = (uint8_t)(0xFCu | (g_hw.dsw_lives & 0x03u));
    uint8_t in2 = (uint8_t)(0xF1u | (g_hw.dsw_in2 & 0x0Eu));

    if (in) {
        if (in->right)  in0 &= (uint8_t)~0x10u;
        if (in->left)   in0 &= (uint8_t)~0x20u;

        if (in->coin && !g_hw.coin_prev) {
            g_hw.coin_pulse = 3u;
        }
        g_hw.coin_prev = in->coin ? 1u : 0u;
        if (g_hw.coin_pulse > 0u) {
            in0 &= (uint8_t)~0x80u; /* Coin 1 */
            g_hw.coin_pulse--;
        }

        if (in->start2) in1 &= (uint8_t)~0x40u;
        if (in->start1) in1 &= (uint8_t)~0x80u;

        if (in->up)     in2 &= (uint8_t)~0x10u;
        if (in->down)   in2 &= (uint8_t)~0x40u;
    }

    g_hw.in0 = in0;
    g_hw.in1 = in1;
    g_hw.in2 = in2;
    g_hw.in3 = 0xFFu;
}

static void frogger_on_vblank(Z80CPU *cpu) {
    if (g_hw.irq_enable) {
        cpu->nmi_pending = 1u;
        g_hw.main_nmis++;
    }
}

static void frogger_render_frame(const Z80CPU *cpu) {
    frogger_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *frogger_get_framebuffer(void) {
    return g_video.fb;
}

static int frogger_save_ppm(const char *path) {
    return frogger_video_save_ppm(&g_video, path);
}

static size_t frogger_state_size(void) {
    return sizeof(FroggerStateBlob);
}

static int frogger_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(FroggerStateBlob)) return 0;
    FroggerStateBlob *st = (FroggerStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram_8000,    &g_last_cpu->mem[0x8000], sizeof(st->ram_8000));
    memcpy(st->vram_a800,   &g_last_cpu->mem[0xA800], sizeof(st->vram_a800));
    memcpy(st->objram_b000, &g_last_cpu->mem[0xB000], sizeof(st->objram_b000));
    st->hw = g_hw;
    st->hw.audio = NULL;
    frogger_audio_save(&g_audio, &st->audio);
    return 1;
}

static int frogger_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                              const void *src, size_t size) {
    if (size != sizeof(FroggerStateBlob)) return 0;
    const FroggerStateBlob *st = (const FroggerStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_main_rom, sizeof(g_main_rom));
    memcpy(&cpu->mem[0x8000], st->ram_8000,    sizeof(st->ram_8000));
    memcpy(&cpu->mem[0xA800], st->vram_a800,   sizeof(st->vram_a800));
    memcpy(&cpu->mem[0xB000], st->objram_b000, sizeof(st->objram_b000));

    g_hw = st->hw;
    frogger_apply_dips(cfg);
    g_hw.in0 = 0xFFu;
    g_hw.coin_prev = 0u;
    g_hw.coin_pulse = 0u;
    frogger_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    frogger_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void frogger_print_test_stats(uint64_t frames, double elapsed) {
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
           frogger_audio_is_open());
}

static const GameDriver g_frogger_driver = {
    .id                  = "frogger",
    .title               = "Frogger (Konami 1981)",
    .default_cfg         = "games/frogger/frogger.cfg",
    .default_rom_dir     = "rom/frogger",
    .default_missing     = "faltantes_frogger.txt",
    .default_quicksave   = "quicksave_frogger.bin",
    .default_shot        = "screenshot_frogger.ppm",
    .fb_w                = FROGGER_FB_W,
    .fb_h                = FROGGER_FB_H,
    .target_hz           = FROGGER_TARGET_HZ,
    .cycles_per_frame    = FROGGER_CYCLES_PER_FRAME,
    .state_magic         = FROGGER_STATE_MAGIC,
    .state_version       = FROGGER_STATE_VERSION,
    .load_roms           = frogger_load_roms,
    .reset               = frogger_reset,
    .apply_config        = frogger_apply_dips,
    .set_inputs          = frogger_set_inputs,
    .on_vblank           = frogger_on_vblank,
    .audio_open          = frogger_audio_open,
    .audio_close         = frogger_audio_close,
    .audio_set_muted     = frogger_audio_set_muted,
    .audio_is_muted      = frogger_audio_is_muted,
    .audio_clear_buffers = frogger_audio_clear_buffers,
    .audio_catchup       = frogger_audio_catchup,
    .audio_submit        = frogger_audio_submit,
    .audio_set_speed     = frogger_audio_set_speed,
    .render_frame        = frogger_render_frame,
    .get_framebuffer     = frogger_get_framebuffer,
    .save_ppm            = frogger_save_ppm,
    .state_size          = frogger_state_size,
    .save_state          = frogger_save_state,
    .load_state          = frogger_load_state,
    .print_test_stats    = frogger_print_test_stats,
    .num_buttons         = 0,
    .has_difficulty      = 0,
    .has_overclock       = 0,
};

const GameDriver *game_get_driver(void) {
    return &g_frogger_driver;
}

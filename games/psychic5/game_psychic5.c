#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Psychic 5 timing from MAME src/mame/jaleco/psychic5.cpp:1199-1212:
 *   Main Z80 = 6.0 MHz, HTOTAL = 394, VTOTAL = 282 -> 54.0015 Hz
 *   111,108 Z80 cycles/frame
 */
#define PSYCHIC5_TARGET_HZ     (6000000.0 / (394.0 * 282.0))
#define PSYCHIC5_STATE_MAGIC   0x54533550u /* "P5ST" little-endian */
#define PSYCHIC5_STATE_VERSION 1u

typedef struct {
    uint8_t           ram_e000[0x1000];
    uint8_t           ram_f200[0x0E00];
    Psychic5HW        hw;
    Psychic5AudioSave audio;
} Psychic5StateBlob;

static uint8_t       g_main_rom[0x8000]; /* p5d (32 KB fixed) */
static uint8_t       g_bank_rom[0x10000]; /* p5e (64 KB banked data) */
static Psychic5HW    g_hw;
static Psychic5Video g_video;
static Psychic5Audio g_audio;
static Z80CPU       *g_last_cpu = NULL;

static uint8_t psychic5_dsw1_from_cfg(const DkongConfig *cfg) {
    /* DSW1 (psychic5.cpp:1069-1092):
     *   bit 0:   Flip Screen (1=Off)
     *   bit 1-2: Unused (11)
     *   bit 3:   Difficulty (1=Normal, 0=Hard)
     *   bit 4:   Cabinet (0=Upright, 1=Cocktail)
     *   bit 5:   Demo Sounds (1=On)
     *   bit 6-7: Lives (0xC0=3, 0x40=4, 0x00=5, 0x80=2)
     */
    if (!cfg) return 0xEFu;
    uint8_t v = 0x27u; /* Flip Off, Unused 11, Demo Sounds On */
    if (cfg->difficulty <= 1) v |= 0x08u; /* Normal */
    if (cfg->cabinet == 0)    v |= 0x10u; /* Cocktail */
    switch (cfg->lives) {
        case 3:  v |= 0xC0u; break;
        case 4:  v |= 0x40u; break;
        case 5:
        case 6:  v |= 0x00u; break;
        default: v |= 0xC0u; break;
    }
    return v;
}

static uint8_t psychic5_dsw2_from_cfg(const DkongConfig *cfg) {
    /* DSW2 (psychic5.cpp:1094-1118):
     *   bit 0:   Invulnerability (1=Off)
     *   bit 1:   Unused (1)
     *   bit 2-4: Coin B (0x1C = 1C_1C)
     *   bit 5-7: Coin A (0xE0=1C_1C, 0x60=2C_1C, 0x40=3C_1C, 0x20=4C_1C, 0x00=5C_1C,
     *                    0xC0=1C_2C, 0xA0=1C_3C, 0x80=1C_4C)
     */
    if (!cfg) return 0xFFu;
    uint8_t v = 0x1Fu; /* Invuln Off, Unused 1, Coin B 1C_1C */
    switch (cfg->coinage) {
        case 0:  v |= 0xE0u; break;
        case 1:  v |= 0x60u; break;
        case 2:  v |= 0x40u; break;
        case 3:  v |= 0x20u; break;
        case 4:  v |= 0x00u; break;
        case 5:  v |= 0xC0u; break;
        case 6:  v |= 0xA0u; break;
        case 7:  v |= 0x80u; break;
        default: v |= 0xE0u; break;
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

static int psychic5_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "p5d", g_main_rom, sizeof(g_main_rom))) return 0;
    if (!load_rom_exact(rom_dir, "p5e", g_bank_rom, sizeof(g_bank_rom))) return 0;
    if (!psychic5_video_load_roms(&g_video, rom_dir)) return 0;
    if (!psychic5_audio_load_roms(&g_audio, rom_dir)) return 0;
    psychic5_audio_bind(&g_audio);
    return 1;
}

static void psychic5_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_main_rom, sizeof(g_main_rom));
    z80_reset(cpu);

    psychic5_hw_init(&g_hw, g_bank_rom);
    g_hw.dsw1 = psychic5_dsw1_from_cfg(cfg);
    g_hw.dsw2 = psychic5_dsw2_from_cfg(cfg);
    psychic5_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    psychic5_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void psychic5_apply_config(const DkongConfig *cfg) {
    g_hw.dsw1 = psychic5_dsw1_from_cfg(cfg);
    g_hw.dsw2 = psychic5_dsw2_from_cfg(cfg);
}

static void psychic5_set_inputs(const GameInputs *in) {
    /* Active-low inputs matching MAME psychic5.cpp:1035-1068 */
    uint8_t sys = 0xFFu;
    uint8_t p1  = 0xFFu;

    if (in->start1) sys &= (uint8_t)~0x01u;
    if (in->start2) sys &= (uint8_t)~0x02u;

    if (in->coin && !g_hw.coin_prev) {
        g_hw.coin_pulse = 3u;
    }
    g_hw.coin_prev = in->coin ? 1u : 0u;
    if (g_hw.coin_pulse > 0u) {
        sys &= (uint8_t)~0x40u;
        g_hw.coin_pulse--;
    }

    if (in->right)   p1 &= (uint8_t)~0x01u;
    if (in->left)    p1 &= (uint8_t)~0x02u;
    if (in->down)    p1 &= (uint8_t)~0x04u;
    if (in->up)      p1 &= (uint8_t)~0x08u;
    if (in->button2) p1 &= (uint8_t)~0x10u; /* Button 2: Jump */
    if (in->jump)    p1 &= (uint8_t)~0x20u; /* Button 1: Attack / Hammer */

    g_hw.sys = sys;
    g_hw.p1  = p1;
    g_hw.p2  = 0xFFu;
}

static void psychic5_run_frame(Z80CPU *cpu, uint64_t target_cycles) {
    psychic5_hw_step_frame(cpu, &g_hw, target_cycles);
}

static void psychic5_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* Interrupts driven by scanline timer in psychic5_hw_step_frame */
}

static void psychic5_render_frame(const Z80CPU *cpu) {
    psychic5_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *psychic5_get_framebuffer(void) {
    return g_video.fb;
}

static int psychic5_save_ppm(const char *path) {
    return psychic5_video_save_ppm(&g_video, path);
}

static size_t psychic5_state_size(void) {
    return sizeof(Psychic5StateBlob);
}

static int psychic5_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(Psychic5StateBlob)) {
        return 0;
    }
    Psychic5StateBlob *st = (Psychic5StateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram_e000, &g_last_cpu->mem[0xE000], sizeof(st->ram_e000));
    memcpy(st->ram_f200, &g_last_cpu->mem[0xF200], sizeof(st->ram_f200));
    st->hw = g_hw;
    st->hw.bankrom = NULL;
    st->hw.audio = NULL;
    psychic5_audio_save(&g_audio, &st->audio);
    return 1;
}

static int psychic5_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(Psychic5StateBlob)) {
        return 0;
    }
    const Psychic5StateBlob *st = (const Psychic5StateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_main_rom, sizeof(g_main_rom));
    memcpy(&cpu->mem[0xE000], st->ram_e000, sizeof(st->ram_e000));
    memcpy(&cpu->mem[0xF200], st->ram_f200, sizeof(st->ram_f200));

    g_hw = st->hw;
    g_hw.bankrom = g_bank_rom;
    g_hw.dsw1 = psychic5_dsw1_from_cfg(cfg);
    g_hw.dsw2 = psychic5_dsw2_from_cfg(cfg);
    g_hw.sys = 0xFFu;
    g_hw.p1  = 0xFFu;
    g_hw.p2  = 0xFFu;
    g_hw.coin_prev = 0u;
    g_hw.coin_pulse = 0u;
    psychic5_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    psychic5_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void psychic5_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu bank=%llu | snd_irq=%llu ym0_wr=%llu ym1_wr=%llu peak=%d snd_miss=%llu",
           (unsigned long long)g_hw.main_irqs,
           (unsigned long long)g_hw.bank_switches,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.ym[0].reg_writes,
           (unsigned long long)g_audio.ym[1].reg_writes,
           (int)g_audio.peak_sample,
           (unsigned long long)g_audio.snd_missing);
}

static const GameDriver g_psychic5_driver = {
    .id                  = "psychic5",
    .title               = "Psychic 5 (Japan, Jaleco 1987)",
    .default_cfg         = "games/psychic5/psychic5.cfg",
    .default_rom_dir     = "rom/psychic5",
    .default_missing     = "faltantes_psychic5.txt",
    .default_quicksave   = "quicksave_psychic5.bin",
    .default_shot        = "screenshot_psychic5.ppm",
    .fb_w                = PSYCHIC5_FB_W,
    .fb_h                = PSYCHIC5_FB_H,
    .target_hz           = PSYCHIC5_TARGET_HZ,
    .cycles_per_frame    = PSYCHIC5_CYCLES_PER_FRAME,
    .state_magic         = PSYCHIC5_STATE_MAGIC,
    .state_version       = PSYCHIC5_STATE_VERSION,
    .load_roms           = psychic5_load_roms,
    .reset               = psychic5_reset,
    .apply_config        = psychic5_apply_config,
    .set_inputs          = psychic5_set_inputs,
    .on_vblank           = psychic5_on_vblank,
    .audio_open          = psychic5_audio_open,
    .audio_close         = psychic5_audio_close,
    .audio_set_muted     = psychic5_audio_set_muted,
    .audio_is_muted      = psychic5_audio_is_muted,
    .audio_clear_buffers = psychic5_audio_clear_buffers,
    .audio_catchup       = psychic5_audio_catchup,
    .audio_submit        = psychic5_audio_submit,
    .audio_set_speed     = psychic5_audio_set_speed,
    .render_frame        = psychic5_render_frame,
    .get_framebuffer     = psychic5_get_framebuffer,
    .save_ppm            = psychic5_save_ppm,
    .state_size          = psychic5_state_size,
    .save_state          = psychic5_save_state,
    .load_state          = psychic5_load_state,
    .print_test_stats    = psychic5_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "ATTACK / HAMMER",
    .btn2_label          = "JUMP",
    .has_difficulty      = 1,
    .run_frame_z80       = psychic5_run_frame,
};

const GameDriver *game_get_driver(void) {
    return &g_psychic5_driver;
}

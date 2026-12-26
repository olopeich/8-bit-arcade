#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Phoenix timing from MAME src/mame/phoenix/phoenix.h:
 *   MASTER_CLOCK = 11.0 MHz
 *   PIXEL/CPU    = 5.50 MHz / 2 = 2.75 MHz
 *   HTOTAL=352, VTOTAL=256 -> 61.03515625 Hz -> 45,056 cycles/frame
 */
#define PHOENIX_CYCLES_PER_FRAME 45056u
#define PHOENIX_TARGET_HZ        (5500000.0 / (352.0 * 256.0))

#define PHOENIX_STATE_MAGIC   0x54535850u /* "PXST" little-endian */
#define PHOENIX_STATE_VERSION 1u

typedef struct {
    PhoenixHWState   hw;
    PhoenixAudioSave audio;
} PhoenixStateBlob;

static uint8_t      g_rom[0x4000]; /* 16 KB 8085A/8080 ROM */
static PhoenixHW    g_hw;
static PhoenixVideo g_video;
static PhoenixAudio g_audio;
static Z80CPU      *g_last_cpu = NULL;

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

static uint8_t px_dsw_from_cfg(const DkongConfig *cfg) {
    /* MAME phoenix.cpp:111-131:
     *   0x03 Lives (0=3, 1=4, 2=5, 3=6)
     *   0x0C Bonus (0=3K/30K, 4=4K/40K, 8=5K/50K, C=6K/60K)
     *   0x10 Coinage (0=1C/1C, 0x10=2C/1C)
     *   0x60 Unknown (default 0x60 = Off)
     */
    uint8_t lives = 0x00u;
    uint8_t bonus = 0x00u;
    uint8_t coin  = 0x00u;

    if (cfg) {
        switch (cfg->lives) {
            case 3: lives = 0x00u; break;
            case 4: lives = 0x01u; break;
            case 5: lives = 0x02u; break;
            case 6: lives = 0x03u; break;
            default: lives = 0x00u; break;
        }
        switch (cfg->bonus) {
            case 7000:  bonus = 0x00u; break;
            case 10000: bonus = 0x04u; break;
            case 15000: bonus = 0x08u; break;
            case 20000: bonus = 0x0Cu; break;
            default:    bonus = 0x00u; break;
        }
        coin = (cfg->coinage == 1) ? 0x10u : 0x00u;
    }
    return (uint8_t)(0x60u | coin | bonus | lives);
}

static int px_load_roms(const char *rom_dir) {
    if (!load_exact(rom_dir, "ic45",       &g_rom[0x0000], 0x800) ||
        !load_exact(rom_dir, "ic46",       &g_rom[0x0800], 0x800) ||
        !load_exact(rom_dir, "ic47",       &g_rom[0x1000], 0x800) ||
        !load_exact(rom_dir, "ic48",       &g_rom[0x1800], 0x800) ||
        !load_exact(rom_dir, "h5-ic49.5a", &g_rom[0x2000], 0x800) ||
        !load_exact(rom_dir, "h6-ic50.6a", &g_rom[0x2800], 0x800) ||
        !load_exact(rom_dir, "h7-ic51.7a", &g_rom[0x3000], 0x800) ||
        !load_exact(rom_dir, "h8-ic52.8a", &g_rom[0x3800], 0x800)) {
        return 0;
    }
    phoenix_audio_bind(&g_audio);
    phoenix_audio_init(&g_audio);
    return phoenix_video_load_roms(&g_video, rom_dir);
}

static void px_apply_config(const DkongConfig *cfg) {
    g_hw.dsw0_low = px_dsw_from_cfg(cfg);
    g_hw.cabinet_cocktail = (cfg && cfg->cabinet == 0) ? 1u : 0u;
    g_hw.state.cocktail_mode = (g_hw.state.vram_pg_index && g_hw.cabinet_cocktail) ? 1u : 0u;
}

static void px_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu, 0, sizeof(*cpu));
    memcpy(&cpu->mem[0x0000], g_rom, sizeof(g_rom));

    phoenix_hw_reset(&g_hw);
    phoenix_audio_bind(&g_audio);
    phoenix_audio_reset(&g_audio, 0);
    g_hw.audio = &g_audio;
    px_apply_config(cfg);
    phoenix_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    z80_reset(cpu);
}

static void px_set_inputs(const GameInputs *in) {
    /* MAME phoenix.cpp:104-146 (active-LOW) */
    uint8_t in0 = 0x0Fu;
    if (in->coin)   in0 &= (uint8_t)~0x01u;
    if (in->start1) in0 &= (uint8_t)~0x02u;
    if (in->start2) in0 &= (uint8_t)~0x04u;

    uint8_t ctrl = 0x0Fu;
    if (in->jump)    ctrl &= (uint8_t)~0x01u; /* Fire (Button 1) */
    if (in->right)   ctrl &= (uint8_t)~0x02u;
    if (in->left)    ctrl &= (uint8_t)~0x04u;
    if (in->button2) ctrl &= (uint8_t)~0x08u; /* Shield (Button 2) */

    g_hw.in0_low = in0;
    g_hw.ctrl_p1 = ctrl;
    g_hw.ctrl_p2 = ctrl;
}

static void px_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* Phoenix polls VBlank on 0x7800 bit 7; no IRQ/NMI */
}

static void px_render_frame(const Z80CPU *cpu) {
    phoenix_video_render(&g_video, cpu->mem, &g_hw);
}

static const uint32_t *px_get_framebuffer(void) {
    return g_video.fb;
}

static int px_save_ppm(const char *path) {
    return phoenix_video_save_ppm(&g_video, path);
}

static size_t px_state_size(void) {
    return sizeof(PhoenixStateBlob);
}

static int px_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(PhoenixStateBlob)) {
        return 0;
    }
    PhoenixStateBlob *st = (PhoenixStateBlob *)dst;
    st->hw = g_hw.state;
    memcpy(st->hw.vram_pages[st->hw.vram_pg_index], &g_last_cpu->mem[0x4000], 0x1000);
    phoenix_audio_save(&g_audio, &st->audio);
    return 1;
}

static int px_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                         const void *src, size_t size) {
    if (size != sizeof(PhoenixStateBlob)) {
        return 0;
    }
    const PhoenixStateBlob *st = (const PhoenixStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0000], g_rom, sizeof(g_rom));

    g_hw.state = st->hw;
    memcpy(&cpu->mem[0x4000], g_hw.state.vram_pages[g_hw.state.vram_pg_index], 0x1000);
    g_hw.in0_low = 0x0Fu;
    g_hw.ctrl_p1 = 0x0Fu;
    g_hw.ctrl_p2 = 0x0Fu;
    px_apply_config(cfg);
    phoenix_audio_bind(&g_audio);
    phoenix_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    phoenix_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void px_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("vb=%llu ca=%llu cb=%llu mel=%llu peak=%d",
           (unsigned long long)g_hw.state.vblank_polls,
           (unsigned long long)g_audio.ctrl_a_writes,
           (unsigned long long)g_audio.ctrl_b_writes,
           (unsigned long long)g_audio.melody_changes,
           (int)g_audio.peak_sample);
}

static const GameDriver g_phoenix_driver = {
    .id                  = "phoenix",
    .title               = "Phoenix (Amstar)",
    .default_cfg         = "games/phoenix/phoenix.cfg",
    .default_rom_dir     = "rom/phoenix",
    .default_missing     = "faltantes_phoenix.txt",
    .default_quicksave   = "quicksave_phoenix.bin",
    .default_shot        = "screenshot_phoenix.ppm",
    .fb_w                = PHOENIX_FB_W,
    .fb_h                = PHOENIX_FB_H,
    .target_hz           = PHOENIX_TARGET_HZ,
    .cycles_per_frame    = PHOENIX_CYCLES_PER_FRAME,
    .state_magic         = PHOENIX_STATE_MAGIC,
    .state_version       = PHOENIX_STATE_VERSION,
    .load_roms           = px_load_roms,
    .apply_config        = px_apply_config,
    .set_inputs          = px_set_inputs,
    .audio_open          = phoenix_audio_open,
    .audio_close         = phoenix_audio_close,
    .audio_set_muted     = phoenix_audio_set_muted,
    .audio_is_muted      = phoenix_audio_is_muted,
    .audio_clear_buffers = phoenix_audio_clear_buffers,
    .audio_catchup       = phoenix_audio_catchup,
    .audio_submit        = phoenix_audio_submit,
    .audio_set_speed     = phoenix_audio_set_speed,
    .get_framebuffer     = px_get_framebuffer,
    .save_ppm            = px_save_ppm,
    .state_size          = px_state_size,
    .save_state          = px_save_state,
    .print_test_stats    = px_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "Fire (Button 1)",
    .btn2_label          = "Shield (Button 2)",
    .has_difficulty      = 0,
    .reset               = px_reset,
    .on_vblank           = px_on_vblank,
    .render_frame        = px_render_frame,
    .load_state          = px_load_state,
};

const GameDriver *game_get_driver(void) {
    return &g_phoenix_driver;
}

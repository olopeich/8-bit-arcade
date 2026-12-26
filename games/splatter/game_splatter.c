#include <stdio.h>
#include <string.h>

#include "audio.h"
#include "game_api.h"
#include "hw.h"
#include "video.h"

/* Exact Namco System 1 timing from MAME namcos1.cpp:
 *   XTAL          = 49.152 MHz
 *   Pixel clock   = XTAL / 8 = 6.144 MHz, HTOTAL=384, VTOTAL=264 -> 60.606061 Hz
 *   MC6809E clock = XTAL / 32 = 1.536 MHz -> 96 cycles/line -> 25,344 cycles/frame
 */
#define SPLATTER_CYCLES_PER_FRAME 25344u
#define SPLATTER_TARGET_HZ        (49152000.0 / (8.0 * 384.0 * 264.0))

#define SPLATTER_STATE_MAGIC   0x54534853u /* "SHST" little-endian */
#define SPLATTER_STATE_VERSION 1u

typedef struct {
    SplatterHWState    hw;
    SplatterVideoState video;
    SplatterAudioSave  audio;
} SplatterStateBlob;

static uint8_t g_mainrom[SPLATTER_MAINROM_SIZE];
static uint8_t g_audiocpu_rom[SPLATTER_AUDIOROM_SIZE];
static uint8_t g_mcu_rom[SPLATTER_MCUROM_SIZE];
static uint8_t g_voice_rom[SPLATTER_VOICEROM_SIZE];
static uint8_t g_tmap_mask[SPLATTER_TMAP_MASK_SIZE];
static uint8_t g_tmap_chr[SPLATTER_TMAP_CHR_SIZE];
static uint8_t g_sprite_rom[SPLATTER_SPRITE_SIZE];

static SplatterVideo g_video;
static SplatterAudio g_audio;
static SplatterHW    g_hw;

SplatterHW *splatter_get_hw(void) {
    return &g_hw;
}

extern void splatter_get_cpu_debug(uint8_t *out_subres, uint32_t *out_main_pc,
                                   uint32_t *out_sub_pc, uint32_t *out_snd_pc,
                                   uint16_t *out_mcu_pc);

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

static int splatter_load_roms(const char *rom_dir) {
    static const char *const k_prg[8] = {
        "sh1_prg0.bin", "sh1_prg1.bin", "sh1_prg2.bin", "sh1_prg3.bin",
        "sh1_prg4.bin", "sh3_prg5.bin", "sh3_prg6.bin", "sh3_prg7.bin",
    };
    static const char *const k_snd[2] = { "sh1_snd0b.bin", "sh1_snd1.bin" };
    static const char *const k_voi[4] = {
        "sh_voi-0.bin", "sh_voi-1.bin", "sh_voi-2.bin", "sh_voi-3.bin",
    };
    static const char *const k_chr[6] = {
        "sh_chr-0.bin", "sh_chr-1.bin", "sh_chr-2.bin",
        "sh_chr-3.bin", "sh_chr-4.bin", "sh_chr-5.bin",
    };
    static const char *const k_obj[8] = {
        "sh_obj-0.bin", "sh_obj-1.bin", "sh_obj-2.bin", "sh_obj-3.bin",
        "sh_obj-4.bin", "sh_obj-5.bin", "sh_obj-6.bin", "sh_obj-7.bin",
    };

    for (int i = 0; i < 8; i++) {
        if (!load_exact(rom_dir, k_prg[i], &g_mainrom[i * 0x10000], 0x10000)) return 0;
    }
    for (int i = 0; i < 2; i++) {
        if (!load_exact(rom_dir, k_snd[i], &g_audiocpu_rom[i * 0x10000], 0x10000)) return 0;
    }
    if (!load_exact(rom_dir, "cus64-64a1.mcu", g_mcu_rom, 0x01000)) return 0;
    for (int i = 0; i < 4; i++) {
        if (!load_exact(rom_dir, k_voi[i], &g_voice_rom[i * 0x20000], 0x20000)) return 0;
    }
    if (!load_exact(rom_dir, "sh_chr-8.bin", g_tmap_mask, 0x20000)) return 0;
    for (int i = 0; i < 6; i++) {
        if (!load_exact(rom_dir, k_chr[i], &g_tmap_chr[i * 0x20000], 0x20000)) return 0;
    }
    for (int i = 0; i < 8; i++) {
        if (!load_exact(rom_dir, k_obj[i], &g_sprite_rom[i * 0x20000], 0x20000)) return 0;
    }

    splatter_video_init(&g_video, g_tmap_chr, g_tmap_mask, g_sprite_rom);
    splatter_audio_init(&g_audio);
    splatter_hw_init(&g_hw, g_mainrom, g_audiocpu_rom, g_mcu_rom, g_voice_rom,
                     &g_video, &g_audio);
    return 1;
}

static void splatter_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    (void)cpu;
    (void)missing_path;
    splatter_hw_reset(&g_hw, cfg);
}

static void splatter_apply_config(const DkongConfig *cfg) {
    splatter_hw_apply_config(&g_hw, cfg);
}

static void splatter_set_inputs(const GameInputs *in) {
    splatter_hw_set_inputs(&g_hw, in);
}

static void splatter_on_vblank(Z80CPU *cpu) {
    (void)cpu;
    splatter_video_copy_sprites(&g_video);
}

static int splatter_drv_audio_open(void) { return splatter_audio_open_waveout(&g_audio); }
static void splatter_drv_audio_close(void) { splatter_audio_shutdown(&g_audio); }
static void splatter_drv_audio_set_muted(int muted) { splatter_audio_set_muted(&g_audio, muted); }
static int splatter_drv_audio_is_muted(void) { return g_audio.muted; }
static void splatter_drv_audio_clear_buffers(void) { splatter_audio_clear_buffers(&g_audio); }
static void splatter_drv_audio_catchup(uint64_t cpu_cycles) { splatter_audio_catchup(&g_audio, cpu_cycles); }
static void splatter_drv_audio_submit(void) { splatter_audio_submit(&g_audio); }
static void splatter_drv_audio_set_speed(double speed_ratio) { splatter_audio_set_speed(&g_audio, speed_ratio); }

static void splatter_render_frame(const Z80CPU *cpu) {
    (void)cpu;
    splatter_video_render(&g_video);
}

static const uint32_t *splatter_get_framebuffer(void) {
    return g_video.fb;
}

static int splatter_save_ppm(const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Cannot write PPM '%s'\n", path);
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", SPLATTER_FB_W, SPLATTER_FB_H);
    uint8_t row[SPLATTER_FB_W * 3];
    for (int y = 0; y < SPLATTER_FB_H; y++) {
        const uint32_t *src = &g_video.fb[y * SPLATTER_FB_W];
        for (int x = 0; x < SPLATTER_FB_W; x++) {
            uint32_t p = src[x];
            row[x * 3 + 0] = (uint8_t)((p >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((p >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(p & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

static size_t splatter_state_size(void) {
    return sizeof(SplatterStateBlob);
}

static int splatter_save_state(void *dst, size_t cap) {
    if (cap < sizeof(SplatterStateBlob)) {
        return 0;
    }
    SplatterStateBlob blob;
    splatter_hw_get_save(&g_hw, &blob.hw);
    splatter_video_get_save(&g_video, &blob.video);
    splatter_audio_get_save(&g_audio, &blob.audio);
    memcpy(dst, &blob, sizeof(blob));
    return 1;
}

static int splatter_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    (void)cpu;
    (void)cfg;
    (void)missing_path;
    if (size != sizeof(SplatterStateBlob)) {
        return 0;
    }
    SplatterStateBlob blob;
    memcpy(&blob, src, sizeof(blob));
    splatter_hw_set_save(&g_hw, &blob.hw);
    splatter_video_set_save(&g_video, &blob.video);
    splatter_audio_set_save(&g_audio, &blob.audio);
    return 1;
}

static void splatter_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    uint8_t subres = 0;
    uint32_t mpc = 0, spc = 0, apc = 0;
    uint16_t upc = 0;
    splatter_get_cpu_debug(&subres, &mpc, &spc, &apc, &upc);
    printf("subres=%u main=0x%06X sub=0x%06X snd=0x%06X mcu=0x%04X flip=%u clip=(%u..%u,%u..%u)"
           " ym_w=%llu ym_kon=%llu ym_firq=%llu cus_w=%llu dac_w=%llu peak=%d",
           (unsigned)subres, (unsigned)mpc, (unsigned)spc, (unsigned)apc, (unsigned)upc,
           (unsigned)g_video.flip_screen,
           (unsigned)g_video.c116_regs[0], (unsigned)g_video.c116_regs[1],
           (unsigned)g_video.c116_regs[2], (unsigned)g_video.c116_regs[3],
           (unsigned long long)g_audio.ym.reg_writes,
           (unsigned long long)g_audio.ym.key_ons,
           (unsigned long long)g_audio.ym_firqs,
           (unsigned long long)g_audio.cus30.reg_writes,
           (unsigned long long)g_audio.dac_writes,
           (int)g_audio.peak_sample);
}

static const GameDriver g_splatter_driver = {
    .id               = "splatter",
    .title            = "Splatterhouse (World, SH3)",
    .default_cfg      = "games/splatter/splatter.cfg",
    .default_rom_dir  = "rom/splatter",
    .default_missing  = "faltantes_splatter.txt",
    .default_quicksave = "quicksave_splatter.bin",
    .default_shot     = "screenshot_splatter.ppm",
    .fb_w             = SPLATTER_FB_W,
    .fb_h             = SPLATTER_FB_H,
    .target_hz        = SPLATTER_TARGET_HZ,
    .cycles_per_frame = SPLATTER_CYCLES_PER_FRAME,
    .state_magic      = SPLATTER_STATE_MAGIC,
    .state_version    = SPLATTER_STATE_VERSION,
    .load_roms        = splatter_load_roms,
    .reset            = splatter_reset,
    .apply_config     = splatter_apply_config,
    .set_inputs       = splatter_set_inputs,
    .on_vblank        = splatter_on_vblank,
    .audio_open       = splatter_drv_audio_open,
    .audio_close      = splatter_drv_audio_close,
    .audio_set_muted  = splatter_drv_audio_set_muted,
    .audio_is_muted   = splatter_drv_audio_is_muted,
    .audio_clear_buffers = splatter_drv_audio_clear_buffers,
    .audio_catchup    = splatter_drv_audio_catchup,
    .audio_submit     = splatter_drv_audio_submit,
    .audio_set_speed  = splatter_drv_audio_set_speed,
    .render_frame     = splatter_render_frame,
    .get_framebuffer  = splatter_get_framebuffer,
    .save_ppm         = splatter_save_ppm,
    .state_size       = splatter_state_size,
    .save_state       = splatter_save_state,
    .load_state       = splatter_load_state,
    .print_test_stats = splatter_print_test_stats,
    .num_buttons      = 2,
    .btn1_label       = "Attack",
    .btn2_label       = "Jump",
    .btn3_label       = NULL,
    .has_difficulty   = 0,
    .has_overclock    = 0,
};

const GameDriver *game_get_driver(void) {
    return &g_splatter_driver;
}

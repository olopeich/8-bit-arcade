#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Bomb Jack (Tehkan 1984) timing from MAME bombjack.cpp:
 *   CLOCK_X1 = 4.000 MHz (Main Z80), CLOCK_X2 = 12.000 MHz
 *   HTOTAL = 384, VTOTAL = 264, pixel clock = 6.000 MHz -> 59.185606 Hz
 *   67,584 Z80 cycles per frame (264 lines x 256 cycles/line)
 */
#define BOMBJACK_CYCLES_PER_FRAME 67584u
#define BOMBJACK_TARGET_HZ        (6000000.0 / (384.0 * 264.0))

#define BOMBJACK_STATE_MAGIC   0x54534A42u /* "BJST" little-endian */
#define BOMBJACK_STATE_VERSION 1u

typedef struct {
    uint8_t           ram[0x1800]; /* 0x8000..0x97FF: mainram + videoram + colorram */
    BombjackHW        hw;
    BombjackAudioSave audio;
} BombjackStateBlob;

static uint8_t       g_rom_code[0x8000]; /* 0x0000..0x7FFF (32 KB) */
static uint8_t       g_rom_data[0x2000]; /* 0xC000..0xDFFF (8 KB, 13.1r) */
static BombjackHW    g_hw;
static BombjackVideo g_video;
static BombjackAudio g_audio;
static Z80CPU       *g_last_cpu = NULL;

static uint8_t bombjack_sw1_from_cfg(const DkongConfig *cfg) {
    /* MAME bombjack.cpp SW1:
     *   bits 0-1: Coin A (0x00=1C/1C, 0x01=1C/2C, 0x02=1C/3C, 0x03=1C/6C)
     *   bits 2-3: Coin B (0x00=1C/1C, 0x04=2C/1C, 0x08=1C/2C, 0x0C=1C/3C)
     *   bits 4-5: Lives  (0x30=2, 0x00=3, 0x10=4, 0x20=5)
     *   bit 6:    Cabinet (0x40=Upright, 0x00=Cocktail)
     *   bit 7:    Demo Sounds (0x80=On, 0x00=Off)
     */
    if (!cfg) {
        return 0xC0u;
    }
    uint8_t v = 0x80u; /* Demo Sounds On */
    if (cfg->cabinet) v |= 0x40u; /* Upright */
    switch (cfg->coinage) {
        case 0: v |= 0x00u; break; /* 1C_1C */
        case 1: v |= 0x04u; break; /* Coin B 2C_1C */
        case 5: v |= 0x09u; break; /* 1C_2C */
        case 6: v |= 0x0Eu; break; /* 1C_3C */
        case 7: v |= 0x03u; break; /* Coin A 1C_6C */
        default: v |= 0x00u; break;
    }
    switch (cfg->lives) {
        case 2:  v |= 0x30u; break;
        case 3:  v |= 0x00u; break;
        case 4:  v |= 0x10u; break;
        case 5:  v |= 0x20u; break;
        default: v |= 0x00u; break;
    }
    return v;
}

static uint8_t bombjack_sw2_from_cfg(const DkongConfig *cfg) {
    /* MAME bombjack.cpp SW2:
     *   bits 0-2: Bonus Life (unused in ROM due to RET at 0x5A07; default 0x00)
     *   bits 3-4: Bird Speed    (0x00=Easy, 0x08=Med, 0x10=Hard, 0x18=Hardest)
     *   bits 5-6: Enemies Speed (0x20=Easy, 0x00=Med, 0x40=Hard, 0x60=Hardest)
     *   bit 7:    Special Coin  (0x00=Easy, 0x80=Hard)
     */
    if (!cfg) {
        return 0x50u;
    }
    switch (cfg->difficulty) {
        case 0:  return 0x20u; /* Easy */
        case 1:  return 0x08u; /* Medium */
        case 2:  return 0x50u; /* Hard (arcade default) */
        case 3:  return 0x78u; /* Hardest */
        default: return 0x50u;
    }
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

static int bombjack_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "09_j01b.bin", &g_rom_code[0x0000], 0x2000)) return 0;
    if (!load_rom_exact(rom_dir, "10_l01b.bin", &g_rom_code[0x2000], 0x2000)) return 0;
    if (!load_rom_exact(rom_dir, "11_m01b.bin", &g_rom_code[0x4000], 0x2000)) return 0;
    if (!load_rom_exact(rom_dir, "12_n01b.bin", &g_rom_code[0x6000], 0x2000)) return 0;
    if (!load_rom_exact(rom_dir, "13.1r",       g_rom_data,          0x2000)) return 0;

    if (!bombjack_video_load_roms(&g_video, rom_dir)) return 0;
    if (!bombjack_audio_load_roms(&g_audio, rom_dir)) return 0;

    bombjack_audio_bind(&g_audio);
    return 1;
}

static void bombjack_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0000], g_rom_code, sizeof(g_rom_code));
    memcpy(&cpu->mem[0xC000], g_rom_data, sizeof(g_rom_data));
    z80_reset(cpu);

    bombjack_hw_init(&g_hw);
    g_hw.sw1 = bombjack_sw1_from_cfg(cfg);
    g_hw.sw2 = bombjack_sw2_from_cfg(cfg);

    bombjack_audio_bind(&g_audio);
    bombjack_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    bombjack_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void bombjack_apply_config(const DkongConfig *cfg) {
    g_hw.sw1 = bombjack_sw1_from_cfg(cfg);
    g_hw.sw2 = bombjack_sw2_from_cfg(cfg);
}

static void bombjack_set_inputs(const GameInputs *in) {
    /* MAME bombjack.cpp: ACTIVE-HIGH inputs!
     *   P1:     0x01=Right, 0x02=Left, 0x04=Up, 0x08=Down, 0x10=Jump
     *   SYSTEM: 0x01=Coin1, 0x04=Start1, 0x08=Start2, 0xF0=unused active-low (1)
     */
    uint8_t p1 = 0x00u;
    if (in->right) p1 |= 0x01u;
    if (in->left)  p1 |= 0x02u;
    if (in->up)    p1 |= 0x04u;
    if (in->down)  p1 |= 0x08u;
    if (in->jump)  p1 |= 0x10u;

    uint8_t sys = 0xF0u;
    if (in->coin)   sys |= 0x01u;
    if (in->start1) sys |= 0x04u;
    if (in->start2) sys |= 0x08u;

    g_hw.p1        = p1;
    g_hw.p2        = 0x00u;
    g_hw.system_in = sys;
}

static void bombjack_run_frame(Z80CPU *cpu, uint64_t target_cycles) {
    bombjack_hw_run_frame(cpu, &g_hw, target_cycles);
}

static void bombjack_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* VBlank NMI occurs at scanline 240 inside bombjack_hw_run_frame */
}

static void bombjack_render_frame(const Z80CPU *cpu) {
    bombjack_video_render(&g_video, cpu, &g_hw);
}

static const uint32_t *bombjack_get_framebuffer(void) {
    return g_video.fb;
}

static int bombjack_save_ppm(const char *path) {
    return bombjack_video_save_ppm(&g_video, path);
}

static size_t bombjack_state_size(void) {
    return sizeof(BombjackStateBlob);
}

static int bombjack_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(BombjackStateBlob)) {
        return 0;
    }
    BombjackStateBlob *st = (BombjackStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, &g_last_cpu->mem[0x8000u], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    bombjack_audio_save(&g_audio, &st->audio);
    return 1;
}

static int bombjack_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(BombjackStateBlob)) {
        return 0;
    }
    const BombjackStateBlob *st = (const BombjackStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0000], g_rom_code, sizeof(g_rom_code));
    memcpy(&cpu->mem[0xC000], g_rom_data, sizeof(g_rom_data));
    memcpy(&cpu->mem[0x8000], st->ram, sizeof(st->ram));

    g_hw = st->hw;
    g_hw.sw1       = bombjack_sw1_from_cfg(cfg);
    g_hw.sw2       = bombjack_sw2_from_cfg(cfg);
    g_hw.p1        = 0x00u;
    g_hw.p2        = 0x00u;
    g_hw.system_in = 0xF0u;

    bombjack_audio_bind(&g_audio);
    bombjack_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    bombjack_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void bombjack_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("nmi=%llu | latch=%llu snd_nmi=%llu ay_w=%llu snd_miss=%llu peak=%d",
           (unsigned long long)g_hw.vblank_nmis,
           (unsigned long long)g_hw.snd_latch_writes,
           (unsigned long long)g_audio.snd_nmis,
           (unsigned long long)g_audio.ay_writes,
           (unsigned long long)g_audio.snd_missing,
           (int)g_audio.peak_sample);
}

static const GameDriver g_bombjack_driver = {
    .id                  = "bombjack",
    .title               = "Bomb Jack (Tehkan 1984)",
    .default_cfg         = "games/bombjack/bombjack.cfg",
    .default_rom_dir     = "rom/bombjack",
    .default_missing     = "faltantes_bombjack.txt",
    .default_quicksave   = "quicksave_bombjack.bin",
    .default_shot        = "screenshot_bombjack.ppm",
    .fb_w                = BOMBJACK_FB_W,
    .fb_h                = BOMBJACK_FB_H,
    .target_hz           = BOMBJACK_TARGET_HZ,
    .cycles_per_frame    = BOMBJACK_CYCLES_PER_FRAME,
    .state_magic         = BOMBJACK_STATE_MAGIC,
    .state_version       = BOMBJACK_STATE_VERSION,
    .num_buttons         = 1,
    .btn1_label          = "Jump",
    .btn2_label          = NULL,
    .has_difficulty      = 1,
    .load_roms           = bombjack_load_roms,
    .reset               = bombjack_reset,
    .apply_config        = bombjack_apply_config,
    .set_inputs          = bombjack_set_inputs,
    .run_frame_z80       = bombjack_run_frame,
    .on_vblank           = bombjack_on_vblank,
    .audio_open          = bombjack_audio_open,
    .audio_close         = bombjack_audio_close,
    .audio_set_muted     = bombjack_audio_set_muted,
    .audio_is_muted      = bombjack_audio_is_muted,
    .audio_clear_buffers = bombjack_audio_clear_buffers,
    .audio_catchup       = bombjack_audio_catchup,
    .audio_submit        = bombjack_audio_submit,
    .audio_set_speed     = bombjack_audio_set_speed,
    .render_frame        = bombjack_render_frame,
    .get_framebuffer     = bombjack_get_framebuffer,
    .save_ppm            = bombjack_save_ppm,
    .state_size          = bombjack_state_size,
    .save_state          = bombjack_save_state,
    .load_state          = bombjack_load_state,
    .print_test_stats    = bombjack_print_test_stats,
};

const GameDriver *game_get_driver(void) {
    return &g_bombjack_driver;
}

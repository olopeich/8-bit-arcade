#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Mario Bros. timing from MAME src/mame/nintendo/mario.cpp:834, 859:
 *   Main Z80    = 8 MHz / 2  = 4.000 MHz
 *   Pixel clock = 24 MHz / 4 = 6.000 MHz, HTOTAL=384, VTOTAL=264 -> 59.1856 Hz
 *   Cycles/frame = 4,000,000 / 59.185606 = 67,584
 */
#define MARIO_CYCLES_PER_FRAME 67584u
#define MARIO_TARGET_HZ        (6000000.0 / (384.0 * 264.0))

#define MARIO_STATE_MAGIC   0x5453424Du /* "MBST" little-endian */
#define MARIO_STATE_VERSION 1u

typedef struct {
    uint8_t        ram[0x1800]; /* 0x6000..0x77FF (work + NVRAM + spriteram + videoram) */
    MarioHWState   hw;
    MarioAudioSave audio;
} MarioStateBlob;

static uint8_t    g_rom_lo[0x6000]; /* 0x0000..0x5FFF */
static uint8_t    g_rom_hi[0x1000]; /* 0xF000..0xFFFF */
static MarioHW    g_hw;
static MarioVideo g_video;
static MarioAudio g_audio;
static Z80CPU    *g_last_cpu = NULL;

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

static uint8_t mario_dsw_from_cfg(const DkongConfig *cfg) {
    /* MAME mario.cpp:720-740 (active-HIGH):
     *   0x03 Lives (0=3, 1=4, 2=5, 3=6)
     *   0x0C Coinage (0=1C/1C, 4=2C/1C, 8=1C/2C, C=1C/3C)
     *   0x30 Bonus (0=20k, 10=30k, 20=40k, 30=None)
     *   0xC0 Difficulty (0=Easy, 80=Medium, 40=Hard, C0=Hardest)
     */
    uint8_t dsw = 0x00u;
    if (!cfg) return dsw;

    if (cfg->lives >= 3 && cfg->lives <= 6) {
        dsw |= (uint8_t)(cfg->lives - 3);
    }
    switch (cfg->coinage) {
        case 1:  dsw |= 0x04u; break; /* 2C_1C */
        case 5:  dsw |= 0x08u; break; /* 1C_2C */
        case 6:  dsw |= 0x0Cu; break; /* 1C_3C */
        default: break;               /* 1C_1C */
    }
    switch (cfg->bonus) {
        case 10000: dsw |= 0x10u; break; /* 30k */
        case 15000: dsw |= 0x20u; break; /* 40k */
        case 20000: dsw |= 0x30u; break; /* None */
        default:    break;               /* 20k */
    }
    switch (cfg->difficulty) {
        case 1:  dsw |= 0x80u; break; /* Medium */
        case 2:  dsw |= 0x40u; break; /* Hard */
        case 3:  dsw |= 0xC0u; break; /* Hardest */
        default: break;               /* Easy */
    }
    return dsw;
}

static int mb_load_roms(const char *rom_dir) {
    if (!load_exact(rom_dir, "tma1-c-7f_g.7f", &g_rom_lo[0x0000], 0x2000) ||
        !load_exact(rom_dir, "tma1-c-7e_g.7e", &g_rom_lo[0x2000], 0x2000) ||
        !load_exact(rom_dir, "tma1-c-7d_g.7d", &g_rom_lo[0x4000], 0x2000) ||
        !load_exact(rom_dir, "tma1-c-7c_g.7c", g_rom_hi,           0x1000)) {
        return 0;
    }
    if (!mario_audio_load_roms(&g_audio, rom_dir)) {
        return 0;
    }
    return mario_video_load_roms(&g_video, rom_dir);
}

static void mb_apply_config(const DkongConfig *cfg) {
    g_hw.dsw = mario_dsw_from_cfg(cfg);
}

static void mb_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0000], g_rom_lo, sizeof(g_rom_lo));
    memcpy(&cpu->mem[0xF000], g_rom_hi, sizeof(g_rom_hi));
    z80_reset(cpu);

    mario_hw_reset(&g_hw);
    mb_apply_config(cfg);
    mario_audio_reset(&g_audio, 0);
    g_hw.audio = &g_audio;
    mario_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void mb_set_inputs(const GameInputs *in) {
    /* MAME mario.cpp:699-719 (active-HIGH) */
    uint8_t in0 = 0x00u;
    if (in->right)  in0 |= 0x01u;
    if (in->left)   in0 |= 0x02u;
    if (in->jump)   in0 |= 0x10u;
    if (in->start1) in0 |= 0x20u;
    if (in->start2) in0 |= 0x40u;

    uint8_t in1 = 0x00u;
    if (in->coin)   in1 |= 0x20u;

    g_hw.in0 = in0;
    g_hw.in1 = in1;
}

static void mb_on_vblank(Z80CPU *cpu) {
    if (g_hw.state.nmi_mask) {
        cpu->nmi_pending = 1u;
        g_hw.state.nmi_count++;
    }
}

static int  mb_audio_open(void)            { return mario_audio_open_waveout(&g_audio); }
static void mb_audio_close(void)           { mario_audio_close_waveout(&g_audio); }
static void mb_audio_set_muted(int m)      { g_audio.muted = m ? 1 : 0; }
static int  mb_audio_is_muted(void)        { return g_audio.muted; }
static void mb_audio_clear_buffers(void)   { mario_audio_clear_buffers(&g_audio); }
static void mb_audio_catchup(uint64_t cyc) { mario_audio_catchup(&g_audio, cyc); }
static void mb_audio_submit(void)          { mario_audio_submit(&g_audio); }
static void mb_audio_set_speed(double r)   { g_audio.speed_ratio = (r >= 0.85 && r <= 1.15) ? r : 1.0; }

static void mb_render_frame(const Z80CPU *cpu) {
    mario_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *mb_get_framebuffer(void) {
    return g_video.fb;
}

static int mb_save_ppm(const char *path) {
    return mario_video_save_ppm(&g_video, path);
}

static size_t mb_state_size(void) {
    return sizeof(MarioStateBlob);
}

static int mb_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(MarioStateBlob)) {
        return 0;
    }
    MarioStateBlob *st = (MarioStateBlob *)dst;
    memcpy(st->ram, &g_last_cpu->mem[0x6000], sizeof(st->ram));
    st->hw = g_hw.state;
    mario_audio_save(&g_audio, &st->audio);
    return 1;
}

static int mb_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                         const void *src, size_t size) {
    if (size != sizeof(MarioStateBlob)) {
        return 0;
    }
    const MarioStateBlob *st = (const MarioStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0000], g_rom_lo, sizeof(g_rom_lo));
    memcpy(&cpu->mem[0xF000], g_rom_hi, sizeof(g_rom_hi));
    memcpy(&cpu->mem[0x6000], st->ram,  sizeof(st->ram));

    g_hw.state = st->hw;
    mb_apply_config(cfg);
    g_hw.in0 = 0x00u;
    g_hw.in1 = 0x00u;
    mario_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    mario_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void mb_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("nmi=%llu dma=%llu mcu_cyc=%llu dac_wr=%llu tune_rd=%llu disc=%llu peak=%d",
           (unsigned long long)g_hw.state.nmi_count,
           (unsigned long long)g_hw.state.dma_count,
           (unsigned long long)g_audio.mcu.st.cycles,
           (unsigned long long)g_audio.mcu.st.dac_writes,
           (unsigned long long)g_audio.mcu.st.tune_reads,
           (unsigned long long)g_audio.disc.triggers,
           (int)g_audio.peak_sample);
}

static const GameDriver g_mario_driver = {
    .id                  = "mario",
    .title               = "Mario Bros. (US, revision G)",
    .default_cfg         = "games/mario/mario.cfg",
    .default_rom_dir     = "rom/mario",
    .default_missing     = "faltantes_mario.txt",
    .default_quicksave   = "quicksave_mario.bin",
    .default_shot        = "screenshot_mario.ppm",
    .fb_w                = MARIO_FB_W,
    .fb_h                = MARIO_FB_H,
    .target_hz           = MARIO_TARGET_HZ,
    .cycles_per_frame    = MARIO_CYCLES_PER_FRAME,
    .state_magic         = MARIO_STATE_MAGIC,
    .state_version       = MARIO_STATE_VERSION,
    .load_roms           = mb_load_roms,
    .reset               = mb_reset,
    .apply_config        = mb_apply_config,
    .set_inputs          = mb_set_inputs,
    .on_vblank           = mb_on_vblank,
    .audio_open          = mb_audio_open,
    .audio_close         = mb_audio_close,
    .audio_set_muted     = mb_audio_set_muted,
    .audio_is_muted      = mb_audio_is_muted,
    .audio_clear_buffers = mb_audio_clear_buffers,
    .audio_catchup       = mb_audio_catchup,
    .audio_submit        = mb_audio_submit,
    .audio_set_speed     = mb_audio_set_speed,
    .render_frame        = mb_render_frame,
    .get_framebuffer     = mb_get_framebuffer,
    .save_ppm            = mb_save_ppm,
    .state_size          = mb_state_size,
    .save_state          = mb_save_state,
    .load_state          = mb_load_state,
    .print_test_stats    = mb_print_test_stats,
    .num_buttons         = 1,
    .btn1_label          = "Jump (Button 1)",
    .has_difficulty      = 1,
};

const GameDriver *game_get_driver(void) {
    return &g_mario_driver;
}

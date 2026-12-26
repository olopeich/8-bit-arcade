#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Crazy Climber (US set 1) timing from MAME src/mame/nichibutsu/cclimber.cpp:
 *   Z80 = 18.432 MHz / 3 / 2 = 3,072,000 Hz
 *   Refresh = 60.0 Hz -> 51,200 Z80 cycles/frame
 */
#define CCLIMBER_CYCLES_PER_FRAME 51200u
#define CCLIMBER_TARGET_HZ        60.0

#define CCLIMBER_STATE_MAGIC   0x54534343u /* "CCST" little-endian */
#define CCLIMBER_STATE_VERSION 1u

typedef struct {
    uint8_t           work_ram[0x0400];  /* 0x8000-0x83FF */
    uint8_t           bs_ram[0x0400];    /* 0x8800-0x8BFF */
    uint8_t           video_ram[0x0400]; /* 0x9000-0x93FF */
    uint8_t           misc_ram[0x0400];  /* 0x9800-0x9BFF (scroll, sprites, bs_ctrl) */
    uint8_t           color_ram[0x0400]; /* 0x9C00-0x9FFF */
    CclimberHW        hw;
    CclimberAudioSave audio;
} CclimberStateBlob;

static uint8_t       g_rom_backup[0x5000];
static CclimberHW    g_hw;
static CclimberVideo g_video;
static CclimberAudio g_audio;
static Z80CPU       *g_last_cpu = NULL;
static int           g_cabinet = 1; /* 1=Upright, 0=Cocktail */

static uint8_t cclimber_dsw_from_cfg(const DkongConfig *cfg) {
    /* MAME INPUT_PORTS_START( cclimber ):
     *   bits 0-1: Lives (0=3, 1=4, 2=5, 3=6)
     *   bit  2:   Unused (US set 1)
     *   bit  3:   Rack Test (0=Off)
     *   bits 4-5: Coin A (0x00=1C/1C, 0x10=2C/1C, 0x20=3C/1C, 0x30=4C/1C)
     *   bits 6-7: Coin B / Bonus (0x00=1C/1C & 30k, 0x40=1C/2C & 50k)
     */
    if (!cfg) {
        return 0x00u;
    }
    uint8_t dsw = 0x00u;
    switch (cfg->lives) {
        case 4:  dsw |= 0x01u; break;
        case 5:  dsw |= 0x02u; break;
        case 6:  dsw |= 0x03u; break;
        default: break; /* 3 */
    }
    switch (cfg->coinage) {
        case 1:  dsw |= 0x10u; break; /* 2C_1C */
        case 2:  dsw |= 0x20u; break; /* 3C_1C */
        case 3:  dsw |= 0x30u; break; /* 4C_1C */
        case 4:  dsw |= 0x30u; break; /* 4C_1C max */
        default: break; /* 1C_1C */
    }
    if (cfg->bonus >= 15000) {
        dsw |= 0x40u; /* 50000 bonus life */
    }
    return dsw;
}

static int load_rom_chunk(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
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

static int cc_load_roms(const char *rom_dir) {
    memset(g_rom_backup, 0xFF, sizeof(g_rom_backup));
    if (!load_rom_chunk(rom_dir, "cc11", &g_rom_backup[0x0000], 0x1000) ||
        !load_rom_chunk(rom_dir, "cc10", &g_rom_backup[0x1000], 0x1000) ||
        !load_rom_chunk(rom_dir, "cc09", &g_rom_backup[0x2000], 0x1000) ||
        !load_rom_chunk(rom_dir, "cc08", &g_rom_backup[0x3000], 0x1000) ||
        !load_rom_chunk(rom_dir, "cc07", &g_rom_backup[0x4000], 0x1000)) {
        return 0;
    }
    if (!cclimber_video_load_roms(&g_video, rom_dir)) {
        return 0;
    }
    if (!cclimber_audio_load_roms(&g_audio, rom_dir)) {
        return 0;
    }
    return 1;
}

static void cc_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memset(&cpu->mem[0x5000], 0xFF, 0x1000);
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    z80_reset(cpu);
    cclimber_hw_init(&g_hw);
    g_cabinet = cfg ? (cfg->cabinet ? 1 : 0) : 1;
    g_hw.dsw = cclimber_dsw_from_cfg(cfg);
    g_hw.system = g_cabinet ? 0x10u : 0x00u;
    cclimber_audio_reset(&g_audio, 0);
    g_hw.audio = &g_audio;
    cclimber_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void cc_apply_config(const DkongConfig *cfg) {
    g_cabinet = cfg ? (cfg->cabinet ? 1 : 0) : 1;
    g_hw.dsw = cclimber_dsw_from_cfg(cfg);
}

static void cc_set_inputs(const GameInputs *in) {
    /* MAME INPUT_PORTS_START( cclimber ): BOTH P1 and SYSTEM are active-HIGH! */
    uint8_t p1 = 0x00u;
    if (in->up)      p1 |= 0x01u; /* Left Stick Up */
    if (in->down)    p1 |= 0x02u; /* Left Stick Down */
    if (in->left)    p1 |= 0x04u; /* Left Stick Left */
    if (in->right)   p1 |= 0x08u; /* Left Stick Right */
    if (in->r_up)    p1 |= 0x10u; /* Right Stick Up */
    if (in->r_down)  p1 |= 0x20u; /* Right Stick Down */
    if (in->r_left)  p1 |= 0x40u; /* Right Stick Left */
    if (in->r_right) p1 |= 0x80u; /* Right Stick Right */

    uint8_t sys = g_cabinet ? 0x10u : 0x00u;
    if (in->coin)   sys |= 0x01u;
    if (in->start1) sys |= 0x04u;
    if (in->start2) sys |= 0x08u;

    g_hw.p1 = p1;
    g_hw.p2 = 0x00u;
    g_hw.system = sys;
}

static void cc_on_vblank(Z80CPU *cpu) {
    if (g_hw.nmi_mask) {
        cpu->nmi_pending = 1u;
    }
}

static int  cc_audio_open(void)            { return cclimber_audio_open_waveout(&g_audio); }
static void cc_audio_close(void)           { cclimber_audio_close_waveout(&g_audio); }
static void cc_audio_set_muted(int m)      { g_audio.muted = m ? 1 : 0; }
static int  cc_audio_is_muted(void)        { return g_audio.muted; }
static void cc_audio_clear_buffers(void)   { cclimber_audio_clear_buffers(&g_audio); }
static void cc_audio_catchup(uint64_t cyc) { cclimber_audio_catchup(&g_audio, cyc); }
static void cc_audio_submit(void)          { cclimber_audio_submit(&g_audio); }
static void cc_audio_set_speed(double r)   { g_audio.speed_ratio = (r >= 0.85 && r <= 1.15) ? r : 1.0; }

static void cc_render_frame(const Z80CPU *cpu) {
    cclimber_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *cc_get_framebuffer(void) {
    return g_video.fb;
}

static int cc_save_ppm(const char *path) {
    return cclimber_video_save_ppm(&g_video, path);
}

static size_t cc_state_size(void) {
    return sizeof(CclimberStateBlob);
}

static int cc_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(CclimberStateBlob)) {
        return 0;
    }
    CclimberStateBlob *st = (CclimberStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->work_ram,  &g_last_cpu->mem[0x8000], sizeof(st->work_ram));
    memcpy(st->bs_ram,    &g_last_cpu->mem[0x8800], sizeof(st->bs_ram));
    memcpy(st->video_ram, &g_last_cpu->mem[0x9000], sizeof(st->video_ram));
    memcpy(st->misc_ram,  &g_last_cpu->mem[0x9800], sizeof(st->misc_ram));
    memcpy(st->color_ram, &g_last_cpu->mem[0x9C00], sizeof(st->color_ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    cclimber_audio_save(&g_audio, &st->audio);
    return 1;
}

static int cc_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                         const void *src, size_t size) {
    if (size != sizeof(CclimberStateBlob)) {
        return 0;
    }
    const CclimberStateBlob *st = (const CclimberStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memset(&cpu->mem[0x5000], 0xFF, 0x1000);
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    memcpy(&cpu->mem[0x8000], st->work_ram,  sizeof(st->work_ram));
    memcpy(&cpu->mem[0x8800], st->bs_ram,    sizeof(st->bs_ram));
    memcpy(&cpu->mem[0x9000], st->video_ram, sizeof(st->video_ram));
    memcpy(&cpu->mem[0x9800], st->misc_ram,  sizeof(st->misc_ram));
    memcpy(&cpu->mem[0x9C00], st->color_ram, sizeof(st->color_ram));

    g_hw = st->hw;
    g_cabinet = cfg ? (cfg->cabinet ? 1 : 0) : 1;
    g_hw.dsw = cclimber_dsw_from_cfg(cfg);
    g_hw.p1 = 0x00u;
    g_hw.p2 = 0x00u;
    g_hw.system = g_cabinet ? 0x10u : 0x00u;
    cclimber_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    cclimber_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void cc_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("ay_w=%llu pcm_trig=%llu peak=%d | mmio R/W=%llu/%llu | port R/W=%llu/%llu",
           (unsigned long long)g_audio.ay_writes,
           (unsigned long long)g_audio.pcm_triggers,
           (int)g_audio.peak_sample,
           (unsigned long long)g_hw.mmio_reads,
           (unsigned long long)g_hw.mmio_writes,
           (unsigned long long)g_hw.port_reads,
           (unsigned long long)g_hw.port_writes);
}

static const GameDriver g_cclimber_driver = {
    .id                  = "cclimber",
    .title               = "Crazy Climber (US set 1)",
    .default_cfg         = "games/cclimber/cclimber.cfg",
    .default_rom_dir     = "rom/cclimber",
    .default_missing     = "faltantes_cclimber.txt",
    .default_quicksave   = "quicksave_cclimber.bin",
    .default_shot        = "screenshot_cclimber.ppm",
    .fb_w                = CCLIMBER_FB_W,
    .fb_h                = CCLIMBER_FB_H,
    .target_hz           = CCLIMBER_TARGET_HZ,
    .cycles_per_frame    = CCLIMBER_CYCLES_PER_FRAME,
    .state_magic         = CCLIMBER_STATE_MAGIC,
    .state_version       = CCLIMBER_STATE_VERSION,
    .num_buttons         = 0,
    .btn1_label          = NULL,
    .has_difficulty      = 0,
    .twin_stick          = 1,
    .load_roms           = cc_load_roms,
    .reset               = cc_reset,
    .apply_config        = cc_apply_config,
    .set_inputs          = cc_set_inputs,
    .on_vblank           = cc_on_vblank,
    .audio_open          = cc_audio_open,
    .audio_close         = cc_audio_close,
    .audio_set_muted     = cc_audio_set_muted,
    .audio_is_muted      = cc_audio_is_muted,
    .audio_clear_buffers = cc_audio_clear_buffers,
    .audio_catchup       = cc_audio_catchup,
    .audio_submit        = cc_audio_submit,
    .audio_set_speed     = cc_audio_set_speed,
    .render_frame        = cc_render_frame,
    .get_framebuffer     = cc_get_framebuffer,
    .save_ppm            = cc_save_ppm,
    .state_size          = cc_state_size,
    .save_state          = cc_save_state,
    .load_state          = cc_load_state,
    .print_test_stats    = cc_print_test_stats,
};

const GameDriver *game_get_driver(void) {
    return &g_cclimber_driver;
}

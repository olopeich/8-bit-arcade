#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Crazy Kong Part II (Falcon, cclimber HW) timing from MAME src/mame/nichibutsu/cclimber.cpp:
 *   Z80 = 18.432 MHz / 3 / 2 = 3,072,000 Hz
 *   Refresh = 60.0 Hz -> 51,200 Z80 cycles/frame
 */
#define CKONGPT2_CYCLES_PER_FRAME 51200u
#define CKONGPT2_TARGET_HZ        60.0

#define CKONGPT2_STATE_MAGIC   0x54533243u /* "C2ST" little-endian */
#define CKONGPT2_STATE_VERSION 1u

typedef struct {
    uint8_t        ext_ram[0x0C00];      /* 0x6000-0x6BFF */
    uint8_t        work_ram[0x0400];     /* 0x8000-0x83FF */
    uint8_t        bs_ram[0x0400];       /* 0x8800-0x8BFF */
    uint8_t        video_ram[0x0400];    /* 0x9000-0x93FF */
    uint8_t        misc_ram[0x0400];     /* 0x9800-0x9BFF (scroll, sprites, bs_ctrl) */
    uint8_t        color_ram[0x0400];    /* 0x9C00-0x9FFF */
    CkongHW        hw;
    CkongAudioSave audio;
} CkongPt2StateBlob;

static uint8_t    g_rom_backup[0x6000];
static CkongHW    g_hw;
static CkongVideo g_video;
static CkongAudio g_audio;
static Z80CPU    *g_last_cpu = NULL;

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

static int ck2_load_roms(const char *rom_dir) {
    memset(g_rom_backup, 0xFF, sizeof(g_rom_backup));
    if (!load_rom_chunk(rom_dir, "7.5d",  &g_rom_backup[0x0000], 0x1000) ||
        !load_rom_chunk(rom_dir, "8.5e",  &g_rom_backup[0x1000], 0x1000) ||
        !load_rom_chunk(rom_dir, "9.5h",  &g_rom_backup[0x2000], 0x1000) ||
        !load_rom_chunk(rom_dir, "10.5k", &g_rom_backup[0x3000], 0x1000) ||
        !load_rom_chunk(rom_dir, "11.5l", &g_rom_backup[0x4000], 0x1000) ||
        !load_rom_chunk(rom_dir, "12.5n", &g_rom_backup[0x5000], 0x1000)) {
        return 0;
    }
    if (!ckong_video_load_roms(&g_video, rom_dir)) {
        return 0;
    }
    if (!ckong_audio_load_roms(&g_audio, rom_dir)) {
        return 0;
    }
    return 1;
}

static void ck2_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    z80_reset(cpu);
    ckong_hw_init(&g_hw);
    g_hw.dsw = dkong_config_dsw0(cfg);
    ckong_audio_reset(&g_audio, 0);
    g_hw.audio = &g_audio;
    ckong_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void ck2_apply_config(const DkongConfig *cfg) {
    g_hw.dsw = dkong_config_dsw0(cfg);
}

static void ck2_set_inputs(const GameInputs *in) {
    /* MAME INPUT_PORTS_START( ckong ): P1 active-HIGH, SYSTEM active-LOW */
    uint8_t p1 = 0x00u;
    if (in->jump)  p1 |= 0x08u;
    if (in->up)    p1 |= 0x10u;
    if (in->down)  p1 |= 0x20u;
    if (in->left)  p1 |= 0x40u;
    if (in->right) p1 |= 0x80u;

    uint8_t sys = 0xFFu;
    if (in->coin)   sys &= (uint8_t)(~0x01u);
    if (in->start1) sys &= (uint8_t)(~0x04u);
    if (in->start2) sys &= (uint8_t)(~0x08u);

    g_hw.p1 = p1;
    g_hw.p2 = 0x00u;
    g_hw.system = sys;
}

static void ck2_on_vblank(Z80CPU *cpu) {
    if (g_hw.nmi_mask) {
        cpu->nmi_pending = 1u;
    }
}

static int  ck2_audio_open(void)               { return ckong_audio_open_waveout(&g_audio); }
static void ck2_audio_close(void)              { ckong_audio_close_waveout(&g_audio); }
static void ck2_audio_set_muted(int m)         { g_audio.muted = m ? 1 : 0; }
static int  ck2_audio_is_muted(void)           { return g_audio.muted; }
static void ck2_audio_clear_buffers(void)      { ckong_audio_clear_buffers(&g_audio); }
static void ck2_audio_catchup(uint64_t cyc)    { ckong_audio_catchup(&g_audio, cyc); }
static void ck2_audio_submit(void)             { ckong_audio_submit(&g_audio); }
static void ck2_audio_set_speed(double r)      { g_audio.speed_ratio = (r >= 0.85 && r <= 1.15) ? r : 1.0; }

static void ck2_render_frame(const Z80CPU *cpu) {
    ckong_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *ck2_get_framebuffer(void) {
    return g_video.fb;
}

static int ck2_save_ppm(const char *path) {
    return ckong_video_save_ppm(&g_video, path);
}

static size_t ck2_state_size(void) {
    return sizeof(CkongPt2StateBlob);
}

static int ck2_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(CkongPt2StateBlob)) {
        return 0;
    }
    CkongPt2StateBlob *st = (CkongPt2StateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ext_ram,   &g_last_cpu->mem[0x6000], sizeof(st->ext_ram));
    memcpy(st->work_ram,  &g_last_cpu->mem[0x8000], sizeof(st->work_ram));
    memcpy(st->bs_ram,    &g_last_cpu->mem[0x8800], sizeof(st->bs_ram));
    memcpy(st->video_ram, &g_last_cpu->mem[0x9000], sizeof(st->video_ram));
    memcpy(st->misc_ram,  &g_last_cpu->mem[0x9800], sizeof(st->misc_ram));
    memcpy(st->color_ram, &g_last_cpu->mem[0x9C00], sizeof(st->color_ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    ckong_audio_save(&g_audio, &st->audio);
    return 1;
}

static int ck2_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                          const void *src, size_t size) {
    if (size != sizeof(CkongPt2StateBlob)) {
        return 0;
    }
    const CkongPt2StateBlob *st = (const CkongPt2StateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    memcpy(&cpu->mem[0x6000], st->ext_ram,   sizeof(st->ext_ram));
    memcpy(&cpu->mem[0x8000], st->work_ram,  sizeof(st->work_ram));
    memcpy(&cpu->mem[0x8800], st->bs_ram,    sizeof(st->bs_ram));
    memcpy(&cpu->mem[0x9000], st->video_ram, sizeof(st->video_ram));
    memcpy(&cpu->mem[0x9800], st->misc_ram,  sizeof(st->misc_ram));
    memcpy(&cpu->mem[0x9C00], st->color_ram, sizeof(st->color_ram));

    g_hw = st->hw;
    g_hw.dsw = dkong_config_dsw0(cfg);
    g_hw.p1 = 0x00u;
    g_hw.p2 = 0x00u;
    g_hw.system = 0xFFu;
    ckong_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    ckong_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void ck2_print_test_stats(uint64_t frames, double elapsed) {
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

static const GameDriver g_ckongpt2_driver = {
    .id                = "ckongpt2",
    .title             = "Crazy Kong Part II (Falcon)",
    .default_cfg       = "games/ckongpt2/ckongpt2.cfg",
    .default_rom_dir   = "rom/ckongpt2",
    .default_missing   = "faltantes_ckongpt2.txt",
    .default_quicksave = "quicksave_ckongpt2.bin",
    .default_shot      = "screenshot_ckongpt2.ppm",
    .fb_w              = CKONG_FB_W,
    .fb_h              = CKONG_FB_H,
    .target_hz         = CKONGPT2_TARGET_HZ,
    .cycles_per_frame  = CKONGPT2_CYCLES_PER_FRAME,
    .state_magic       = CKONGPT2_STATE_MAGIC,
    .state_version     = CKONGPT2_STATE_VERSION,
    .load_roms         = ck2_load_roms,
    .reset             = ck2_reset,
    .apply_config      = ck2_apply_config,
    .set_inputs        = ck2_set_inputs,
    .on_vblank         = ck2_on_vblank,
    .audio_open        = ck2_audio_open,
    .audio_close       = ck2_audio_close,
    .audio_set_muted   = ck2_audio_set_muted,
    .audio_is_muted    = ck2_audio_is_muted,
    .audio_clear_buffers = ck2_audio_clear_buffers,
    .audio_catchup     = ck2_audio_catchup,
    .audio_submit      = ck2_audio_submit,
    .audio_set_speed   = ck2_audio_set_speed,
    .render_frame      = ck2_render_frame,
    .get_framebuffer   = ck2_get_framebuffer,
    .save_ppm          = ck2_save_ppm,
    .state_size        = ck2_state_size,
    .save_state        = ck2_save_state,
    .load_state        = ck2_load_state,
    .print_test_stats  = ck2_print_test_stats,
};

const GameDriver *game_get_driver(void) {
    return &g_ckongpt2_driver;
}

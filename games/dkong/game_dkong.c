#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Donkey Kong timing from MAME src/mame/nintendo/dkong.h:
 *   PIXEL_CLOCK = 61.44 MHz / 10 = 6,144,000 Hz
 *   HTOTAL = 384, VTOTAL = 264 -> 60.6060606... Hz
 *   CLOCK_1H (Z80) = 3,072,000 Hz -> 50,688 cycles/frame
 */
#define DKONG_CYCLES_PER_FRAME 50688u
#define DKONG_TARGET_HZ        (6144000.0 / (384.0 * 264.0))

#define DKONG_STATE_MAGIC   0x54534B44u /* "DKST" little-endian */
#define DKONG_STATE_VERSION 4u

typedef struct {
    uint8_t        work_ram[0x0C00];   /* 0x6000-0x6BFF */
    uint8_t        sprite_ram[0x0400]; /* 0x7000-0x73FF */
    uint8_t        video_ram[0x0400];  /* 0x7400-0x77FF */
    DkongHW        hw;
    DkongAudioSave audio;
} DkongStateBlob;

static uint8_t    g_rom_backup[0x4000];
static DkongHW    g_hw;
static DkongVideo g_video;
static DkongAudio g_audio;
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

static int dk_load_roms(const char *rom_dir) {
    memset(g_rom_backup, 0xFF, sizeof(g_rom_backup));
    if (!load_rom_chunk(rom_dir, "c_5et_g.bin", &g_rom_backup[0x0000], 0x1000) ||
        !load_rom_chunk(rom_dir, "c_5ct_g.bin", &g_rom_backup[0x1000], 0x1000) ||
        !load_rom_chunk(rom_dir, "c_5bt_g.bin", &g_rom_backup[0x2000], 0x1000) ||
        !load_rom_chunk(rom_dir, "c_5at_g.bin", &g_rom_backup[0x3000], 0x1000)) {
        return 0;
    }
    if (!dkong_video_load_roms(&g_video, rom_dir)) {
        return 0;
    }
    if (!dkong_audio_load_roms(&g_audio, rom_dir)) {
        return 0;
    }
    return 1;
}

static void dk_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    z80_reset(cpu);
    dkong_hw_init(&g_hw);
    g_hw.dsw0 = dkong_config_dsw0(cfg);
    dkong_audio_reset(&g_audio, 0);
    g_hw.audio = &g_audio;
    dkong_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void dk_apply_config(const DkongConfig *cfg) {
    g_hw.dsw0 = dkong_config_dsw0(cfg);
}

static void dk_set_inputs(const GameInputs *in) {
    uint8_t in0 = 0;
    uint8_t in2 = 0;
    if (in->right)  in0 |= 0x01u;
    if (in->left)   in0 |= 0x02u;
    if (in->up)     in0 |= 0x04u;
    if (in->down)   in0 |= 0x08u;
    if (in->jump)   in0 |= 0x10u;
    if (in->coin)   in2 |= 0x80u;
    if (in->start1) in2 |= 0x04u;
    if (in->start2) in2 |= 0x08u;
    g_hw.in0 = in0;
    g_hw.in1 = 0x00u;
    g_hw.in2 = in2;
}

static void dk_on_vblank(Z80CPU *cpu) {
    if (g_hw.nmi_mask) {
        cpu->nmi_pending = 1u;
    }
}

static int  dk_audio_open(void)               { return dkong_audio_open_waveout(&g_audio); }
static void dk_audio_close(void)              { dkong_audio_close_waveout(&g_audio); }
static void dk_audio_set_muted(int m)         { g_audio.muted = m ? 1 : 0; }
static int  dk_audio_is_muted(void)           { return g_audio.muted; }
static void dk_audio_clear_buffers(void)      { dkong_audio_clear_buffers(&g_audio); }
static void dk_audio_catchup(uint64_t cyc)    { dkong_audio_catchup(&g_audio, cyc); }
static void dk_audio_submit(void)             { dkong_audio_submit(&g_audio); }
static void dk_audio_set_speed(double r)      { g_audio.speed_ratio = (r >= 0.85 && r <= 1.15) ? r : 1.0; }

static void dk_render_frame(const Z80CPU *cpu) {
    dkong_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *dk_get_framebuffer(void) {
    return g_video.fb;
}

static int dk_save_ppm(const char *path) {
    return dkong_video_save_ppm(&g_video, path);
}

static size_t dk_state_size(void) {
    return sizeof(DkongStateBlob);
}

static int dk_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(DkongStateBlob)) {
        return 0;
    }
    DkongStateBlob *st = (DkongStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->work_ram,   &g_last_cpu->mem[0x6000], sizeof(st->work_ram));
    memcpy(st->sprite_ram, &g_last_cpu->mem[0x7000], sizeof(st->sprite_ram));
    memcpy(st->video_ram,  &g_last_cpu->mem[0x7400], sizeof(st->video_ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    dkong_audio_save(&g_audio, &st->audio);
    return 1;
}

static int dk_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                         const void *src, size_t size) {
    if (size != sizeof(DkongStateBlob)) {
        return 0;
    }
    const DkongStateBlob *st = (const DkongStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    memcpy(&cpu->mem[0x6000], st->work_ram,   sizeof(st->work_ram));
    memcpy(&cpu->mem[0x7000], st->sprite_ram, sizeof(st->sprite_ram));
    memcpy(&cpu->mem[0x7400], st->video_ram,  sizeof(st->video_ram));

    g_hw = st->hw;
    g_hw.dsw0 = dkong_config_dsw0(cfg);
    g_hw.in0 = 0;
    g_hw.in1 = 0;
    g_hw.in2 = 0;
    dkong_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    dkong_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void dk_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("dma=%llu (%llu B) | mcu_cyc=%llu irq=%llu dac=%llu peak=%d | disc w/j/s=%llu/%llu/%llu",
           (unsigned long long)g_hw.dma.transfers,
           (unsigned long long)g_hw.dma.bytes_copied,
           (unsigned long long)g_audio.mcu.st.cycles,
           (unsigned long long)g_audio.mcu.st.irq_count,
           (unsigned long long)g_audio.mcu.st.dac_writes,
           (int)g_audio.peak_sample,
           (unsigned long long)g_audio.disc.walk_triggers,
           (unsigned long long)g_audio.disc.jump_triggers,
           (unsigned long long)g_audio.disc.stomp_triggers);
}

static const GameDriver g_dkong_driver = {
    .id                = "dkong",
    .title             = "Donkey Kong (US set 1)",
    .default_cfg       = "games/dkong/dkong.cfg",
    .default_rom_dir   = "rom/dkong",
    .default_missing   = "faltantes_dkong.txt",
    .default_quicksave = "quicksave_dkong.bin",
    .default_shot      = "screenshot_dkong.ppm",
    .fb_w              = DKONG_FB_W,
    .fb_h              = DKONG_FB_H,
    .target_hz         = DKONG_TARGET_HZ,
    .cycles_per_frame  = DKONG_CYCLES_PER_FRAME,
    .state_magic       = DKONG_STATE_MAGIC,
    .state_version     = DKONG_STATE_VERSION,
    .load_roms         = dk_load_roms,
    .reset             = dk_reset,
    .apply_config      = dk_apply_config,
    .set_inputs        = dk_set_inputs,
    .on_vblank         = dk_on_vblank,
    .audio_open        = dk_audio_open,
    .audio_close       = dk_audio_close,
    .audio_set_muted   = dk_audio_set_muted,
    .audio_is_muted    = dk_audio_is_muted,
    .audio_clear_buffers = dk_audio_clear_buffers,
    .audio_catchup     = dk_audio_catchup,
    .audio_submit      = dk_audio_submit,
    .audio_set_speed   = dk_audio_set_speed,
    .render_frame      = dk_render_frame,
    .get_framebuffer   = dk_get_framebuffer,
    .save_ppm          = dk_save_ppm,
    .state_size        = dk_state_size,
    .save_state        = dk_save_state,
    .load_state        = dk_load_state,
    .print_test_stats  = dk_print_test_stats,
};

const GameDriver *game_get_driver(void) {
    return &g_dkong_driver;
}

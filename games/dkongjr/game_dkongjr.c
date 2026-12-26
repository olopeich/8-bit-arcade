#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Donkey Kong Jr. timing (same Nintendo TKG-04 clock tree as dkong):
 *   PIXEL_CLOCK = 6,144,000 Hz, HTOTAL = 384, VTOTAL = 264 -> 60.6060606 Hz
 *   Z80 CLOCK_1H = 3,072,000 Hz -> 50,688 cycles/frame
 */
#define DKJR_CYCLES_PER_FRAME 50688u
#define DKJR_TARGET_HZ        (6144000.0 / (384.0 * 264.0))

#define DKJR_STATE_MAGIC   0x54534A44u /* "DJST" little-endian */
#define DKJR_STATE_VERSION 1u

typedef struct {
    uint8_t       work_ram[0x0C00];   /* 0x6000-0x6BFF */
    uint8_t       sprite_ram[0x0400]; /* 0x7000-0x73FF */
    uint8_t       video_ram[0x0400];  /* 0x7400-0x77FF */
    DkjrHW        hw;
    DkjrAudioSave audio;
} DkjrStateBlob;

static uint8_t   g_rom_backup[0x6000]; /* 24 KB de-interleaved */
static DkjrHW    g_hw;
static DkjrVideo g_video;
static DkjrAudio g_audio;
static Z80CPU   *g_last_cpu = NULL;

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

static int dkjr_load_roms(const char *rom_dir) {
    uint8_t buf[0x2000];
    memset(g_rom_backup, 0xFF, sizeof(g_rom_backup));

    /* Exact MAME ROM_CONTINUE interleaving from dkong.cpp:2539-2554 */
    if (!load_rom_exact(rom_dir, "djr1-c_5b_f-2.5b", buf, 0x2000)) return 0;
    memcpy(&g_rom_backup[0x0000], &buf[0x0000], 0x1000);
    memcpy(&g_rom_backup[0x3000], &buf[0x1000], 0x1000);

    if (!load_rom_exact(rom_dir, "djr1-c_5c_f-2.5c", buf, 0x2000)) return 0;
    memcpy(&g_rom_backup[0x2000], &buf[0x0000], 0x0800);
    memcpy(&g_rom_backup[0x4800], &buf[0x0800], 0x0800);
    memcpy(&g_rom_backup[0x1000], &buf[0x1000], 0x0800);
    memcpy(&g_rom_backup[0x5800], &buf[0x1800], 0x0800);

    if (!load_rom_exact(rom_dir, "djr1-c_5e_f-2.5e", buf, 0x2000)) return 0;
    memcpy(&g_rom_backup[0x4000], &buf[0x0000], 0x0800);
    memcpy(&g_rom_backup[0x2800], &buf[0x0800], 0x0800);
    memcpy(&g_rom_backup[0x5000], &buf[0x1000], 0x0800);
    memcpy(&g_rom_backup[0x1800], &buf[0x1800], 0x0800);

    if (!dkjr_video_load_roms(&g_video, rom_dir)) {
        return 0;
    }
    if (!dkjr_audio_load_roms(&g_audio, rom_dir)) {
        return 0;
    }
    return 1;
}

static void dkjr_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    z80_reset(cpu);
    dkjr_hw_init(&g_hw);
    g_hw.dsw0 = dkong_config_dsw0(cfg);
    dkjr_audio_reset(&g_audio, 0);
    g_hw.audio = &g_audio;
    dkjr_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void dkjr_apply_config(const DkongConfig *cfg) {
    g_hw.dsw0 = dkong_config_dsw0(cfg);
}

static void dkjr_set_inputs(const GameInputs *in) {
    uint8_t in0 = 0;
    uint8_t in2 = 0x40u; /* bit 6 is unattached IP_ACTIVE_LOW custom on dkongjr */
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

static void dkjr_on_vblank(Z80CPU *cpu) {
    if (g_hw.nmi_mask) {
        cpu->nmi_pending = 1u;
    }
}

static int  dkjr_audio_open(void)            { return dkjr_audio_open_waveout(&g_audio); }
static void dkjr_audio_close(void)           { dkjr_audio_close_waveout(&g_audio); }
static void dkjr_audio_set_muted(int m)      { g_audio.muted = m ? 1 : 0; }
static int  dkjr_audio_is_muted(void)        { return g_audio.muted; }
static void dkjr_audio_clear_bufs(void)      { dkjr_audio_clear_buffers(&g_audio); }
static void dkjr_audio_catchup_cb(uint64_t c){ dkjr_audio_catchup(&g_audio, c); }
static void dkjr_audio_submit_cb(void)       { dkjr_audio_submit(&g_audio); }
static void dkjr_audio_set_speed(double r)   { g_audio.speed_ratio = (r >= 0.85 && r <= 1.15) ? r : 1.0; }

static void dkjr_render_frame(const Z80CPU *cpu) {
    dkjr_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *dkjr_get_framebuffer(void) {
    return g_video.fb;
}

static int dkjr_save_ppm(const char *path) {
    return dkjr_video_save_ppm(&g_video, path);
}

static size_t dkjr_state_size(void) {
    return sizeof(DkjrStateBlob);
}

static int dkjr_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(DkjrStateBlob)) {
        return 0;
    }
    DkjrStateBlob *st = (DkjrStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->work_ram,   &g_last_cpu->mem[0x6000], sizeof(st->work_ram));
    memcpy(st->sprite_ram, &g_last_cpu->mem[0x7000], sizeof(st->sprite_ram));
    memcpy(st->video_ram,  &g_last_cpu->mem[0x7400], sizeof(st->video_ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    dkjr_audio_save(&g_audio, &st->audio);
    return 1;
}

static int dkjr_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                           const void *src, size_t size) {
    if (size != sizeof(DkjrStateBlob)) {
        return 0;
    }
    const DkjrStateBlob *st = (const DkjrStateBlob *)src;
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
    g_hw.in2 = 0x40u;
    dkjr_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    dkjr_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void dkjr_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("dma=%llu (%llu B) | mcu_cyc=%llu irq=%llu dac=%llu peak=%d | disc w/j/c/f=%llu/%llu/%llu/%llu",
           (unsigned long long)g_hw.dma.transfers,
           (unsigned long long)g_hw.dma.bytes_copied,
           (unsigned long long)g_audio.mcu.st.cycles,
           (unsigned long long)g_audio.mcu.st.irq_count,
           (unsigned long long)g_audio.mcu.st.dac_writes,
           (int)g_audio.peak_sample,
           (unsigned long long)g_audio.disc.walk_triggers,
           (unsigned long long)g_audio.disc.jump_triggers,
           (unsigned long long)g_audio.disc.climb_triggers,
           (unsigned long long)g_audio.disc.fall_triggers);
}

static const GameDriver g_dkongjr_driver = {
    .id                  = "dkongjr",
    .title               = "Donkey Kong Jr. (US set F-2)",
    .default_cfg         = "games/dkongjr/dkongjr.cfg",
    .default_rom_dir     = "rom/dkongjr",
    .default_missing     = "faltantes_dkongjr.txt",
    .default_quicksave   = "quicksave_dkongjr.bin",
    .default_shot        = "screenshot_dkongjr.ppm",
    .fb_w                = DKJR_FB_W,
    .fb_h                = DKJR_FB_H,
    .target_hz           = DKJR_TARGET_HZ,
    .cycles_per_frame    = DKJR_CYCLES_PER_FRAME,
    .state_magic         = DKJR_STATE_MAGIC,
    .state_version       = DKJR_STATE_VERSION,
    .load_roms           = dkjr_load_roms,
    .reset               = dkjr_reset,
    .apply_config        = dkjr_apply_config,
    .set_inputs          = dkjr_set_inputs,
    .on_vblank           = dkjr_on_vblank,
    .audio_open          = dkjr_audio_open,
    .audio_close         = dkjr_audio_close,
    .audio_set_muted     = dkjr_audio_set_muted,
    .audio_is_muted      = dkjr_audio_is_muted,
    .audio_clear_buffers = dkjr_audio_clear_bufs,
    .audio_catchup       = dkjr_audio_catchup_cb,
    .audio_submit        = dkjr_audio_submit_cb,
    .audio_set_speed     = dkjr_audio_set_speed,
    .render_frame        = dkjr_render_frame,
    .get_framebuffer     = dkjr_get_framebuffer,
    .save_ppm            = dkjr_save_ppm,
    .state_size          = dkjr_state_size,
    .save_state          = dkjr_save_state,
    .load_state          = dkjr_load_state,
    .print_test_stats    = dkjr_print_test_stats,
};

const GameDriver *game_get_driver(void) {
    return &g_dkongjr_driver;
}

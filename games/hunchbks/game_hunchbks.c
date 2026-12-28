#include "audio.h"
#include "game_api.h"
#include "hw.h"
#include "s2650_gen.h"
#include "video.h"

#include <stdio.h>
#include <string.h>

/* Clean-room Century Hunchback (Scramble hardware) driver (BSD-3-Clause). */

#define HUNCHBKS_STATE_MAGIC   0x48425343u /* "HBSC" */
#define HUNCHBKS_STATE_VERSION 1u

static HunchbksHW    g_hw;
static HunchbksAudio g_audio;

typedef struct {
    uint8_t videoram[0x0400];
    uint8_t attributesram[0x0040];
    uint8_t spriteram[0x0020];
    uint8_t bulletsram[0x0020];
    uint8_t ram_1480[0x0080];
    uint8_t work_ram[0x0400];
    uint8_t flip_x;
    uint8_t flip_y;
    uint8_t in_vblank;
    uint8_t ppi0_ctrl;
    uint8_t ppi1_a;
    uint8_t ppi1_b;
    uint8_t ppi1_c;
    uint8_t ppi1_ctrl;
    HunchbksAudioSave audio;
} HunchbksStateBlob;

static int drv_load_roms(const char *rom_dir) {
    if (!hunchbks_load_roms(&g_hw, rom_dir)) {
        return 0;
    }
    if (!hunchbks_audio_load_roms(&g_audio, rom_dir)) {
        return 0;
    }
    hunchbks_audio_bind(&g_audio);
    hunchbks_video_init(&g_hw);
    return 1;
}

static void drv_reset_s2650(S2650CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    hunchbks_audio_bind(&g_audio);
    hunchbks_audio_reset(&g_audio);
    g_hw.audio = &g_audio;
    hunchbks_hw_reset(&g_hw, cpu, cfg, missing_path);
}

static void drv_apply_config(const DkongConfig *cfg) {
    hunchbks_hw_apply_config(&g_hw, cfg);
}

static void drv_set_inputs(const GameInputs *in) {
    hunchbks_hw_set_inputs(&g_hw, in);
}

static void drv_run_frame_s2650(S2650CPU *cpu, uint64_t target_cycles) {
    uint64_t active_end = (target_cycles > HUNCHBKS_VBLANK_CYC)
                        ? (target_cycles - HUNCHBKS_VBLANK_CYC)
                        : target_cycles;

    /* Active display slice */
    g_hw.in_vblank = 0u;
    if (cpu->cycles < active_end && !cpu->stop) {
        game_s2650_run(cpu, active_end);
    }
    hunchbks_audio_catchup(cpu->cycles);

    /* VBlank start: render frame, raise SENSE and assert IRQ (vector 0x03) */
    hunchbks_video_render(&g_hw);
    g_hw.in_vblank = 1u;
    s2650_set_irq(cpu, 1);

    /* VBlank slice (2500 us @ 3.072 MHz) */
    if (cpu->cycles < target_cycles && !cpu->stop) {
        game_s2650_run(cpu, target_cycles);
    }
    hunchbks_audio_catchup(cpu->cycles);
    g_hw.in_vblank = 0u;
}

static void drv_on_vblank_s2650(S2650CPU *cpu) {
    (void)cpu;
}

static void drv_render_frame_s2650(const S2650CPU *cpu) {
    (void)cpu;
    /* Frame already rendered at VBlank start inside drv_run_frame_s2650 */
}

static size_t drv_state_size(void) {
    return sizeof(HunchbksStateBlob);
}

static int drv_save_state(void *dst, size_t cap) {
    if (cap < sizeof(HunchbksStateBlob)) {
        return 0;
    }
    HunchbksStateBlob *st = (HunchbksStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->videoram,      g_hw.videoram,      sizeof(st->videoram));
    memcpy(st->attributesram, g_hw.attributesram, sizeof(st->attributesram));
    memcpy(st->spriteram,     g_hw.spriteram,     sizeof(st->spriteram));
    memcpy(st->bulletsram,    g_hw.bulletsram,    sizeof(st->bulletsram));
    memcpy(st->ram_1480,      g_hw.ram_1480,      sizeof(st->ram_1480));
    memcpy(st->work_ram,      g_hw.work_ram,      sizeof(st->work_ram));
    st->flip_x    = g_hw.flip_x;
    st->flip_y    = g_hw.flip_y;
    st->in_vblank = g_hw.in_vblank;
    st->ppi0_ctrl = g_hw.ppi0_ctrl;
    st->ppi1_a    = g_hw.ppi1_a;
    st->ppi1_b    = g_hw.ppi1_b;
    st->ppi1_c    = g_hw.ppi1_c;
    st->ppi1_ctrl = g_hw.ppi1_ctrl;
    hunchbks_audio_save(&g_audio, &st->audio);
    return 1;
}

static int drv_load_state_s2650(S2650CPU *cpu, const DkongConfig *cfg,
                                const char *missing_path,
                                const void *src, size_t size) {
    if (size != sizeof(HunchbksStateBlob)) {
        return 0;
    }
    const HunchbksStateBlob *st = (const HunchbksStateBlob *)src;
    memcpy(g_hw.videoram,      st->videoram,      sizeof(st->videoram));
    memcpy(g_hw.attributesram, st->attributesram, sizeof(st->attributesram));
    memcpy(g_hw.spriteram,     st->spriteram,     sizeof(st->spriteram));
    memcpy(g_hw.bulletsram,    st->bulletsram,    sizeof(st->bulletsram));
    memcpy(g_hw.ram_1480,      st->ram_1480,      sizeof(st->ram_1480));
    memcpy(g_hw.work_ram,      st->work_ram,      sizeof(st->work_ram));
    g_hw.flip_x     = st->flip_x;
    g_hw.flip_y     = st->flip_y;
    g_hw.in_vblank  = st->in_vblank;
    g_hw.ppi0_ctrl  = st->ppi0_ctrl;
    g_hw.ppi1_a     = st->ppi1_a;
    g_hw.ppi1_b     = st->ppi1_b;
    g_hw.ppi1_c     = st->ppi1_c;
    g_hw.ppi1_ctrl  = st->ppi1_ctrl;
    g_hw.coin_prev  = 0u;
    g_hw.coin_pulse = 0u;

    hunchbks_hw_apply_config(&g_hw, cfg);
    hunchbks_hw_rebind(&g_hw, cpu, missing_path);
    hunchbks_audio_bind(&g_audio);
    hunchbks_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    return 1;
}

static void drv_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu cmd=%llu | aud_irq=%llu latch_r=%llu ay_wr=%llu snd_miss=%llu(0x%04X) | peak=%d",
           (unsigned long long)g_hw.irq_count,
           (unsigned long long)g_hw.audio_cmds,
           (unsigned long long)g_audio.irq_triggers,
           (unsigned long long)g_audio.latch_reads,
           (unsigned long long)g_audio.ay_writes,
           (unsigned long long)g_audio.snd_missing,
           (unsigned)g_audio.snd_cpu.missing_pc,
           (int)g_audio.peak_sample);
}

static const GameDriver g_hunchbks_driver = {
    .id                = "hunchbks",
    .title             = "Hunchback (Scramble hardware)",
    .default_cfg       = "games/hunchbks/hunchbks.cfg",
    .default_rom_dir   = "rom/hunchbks",
    .default_missing   = "faltantes_hunchbks.txt",
    .default_quicksave = "quicksave_hunchbks.bin",
    .default_shot      = "screenshot_hunchbks.ppm",

    .fb_w              = HUNCHBKS_FB_W,
    .fb_h              = HUNCHBKS_FB_H,
    .target_hz         = HUNCHBKS_FPS,
    .cycles_per_frame  = HUNCHBKS_CYC_PER_FRAME,
    .state_magic       = HUNCHBKS_STATE_MAGIC,
    .state_version     = HUNCHBKS_STATE_VERSION,

    .load_roms         = drv_load_roms,
    .apply_config      = drv_apply_config,
    .set_inputs        = drv_set_inputs,

    .audio_open          = hunchbks_audio_open,
    .audio_close         = hunchbks_audio_close,
    .audio_set_muted     = hunchbks_audio_set_muted,
    .audio_is_muted      = hunchbks_audio_is_muted,
    .audio_clear_buffers = hunchbks_audio_clear_buffers,
    .audio_catchup       = hunchbks_audio_catchup,
    .audio_submit        = hunchbks_audio_submit,
    .audio_set_speed     = hunchbks_audio_set_speed,

    .get_framebuffer   = hunchbks_video_framebuffer,
    .save_ppm          = hunchbks_video_save_ppm,

    .state_size        = drv_state_size,
    .save_state        = drv_save_state,

    .print_test_stats  = drv_print_test_stats,

    .num_buttons       = 1,
    .btn1_label        = "Jump",
    .has_difficulty    = 0,
    .has_overclock     = 0,

    .reset_s2650        = drv_reset_s2650,
    .on_vblank_s2650    = drv_on_vblank_s2650,
    .render_frame_s2650 = drv_render_frame_s2650,
    .load_state_s2650   = drv_load_state_s2650,
    .run_frame_s2650    = drv_run_frame_s2650,
};

const GameDriver *game_get_driver(void) {
    return &g_hunchbks_driver;
}

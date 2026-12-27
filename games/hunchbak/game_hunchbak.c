#include "audio.h"
#include "game_api.h"
#include "hw.h"
#include "s2650_gen.h"
#include "video.h"

#include <stdio.h>
#include <string.h>

/* Clean-room Century CVS game driver for Hunchback (set 1) (BSD-3-Clause). */

#define HUNCHBAK_STATE_MAGIC   0x48424356u /* "HBCV" */
#define HUNCHBAK_STATE_VERSION 2u

static HunchbakHW    g_hw;
static HunchbakAudio g_audio;

typedef struct {
    uint8_t  sys_ram[0x0400];
    uint8_t  video_ram[0x0400];
    uint8_t  color_ram[0x0400];
    uint8_t  bullet_ram[0x0100];
    uint8_t  palette_ram[0x10];
    uint8_t  char_ram[3 * 0x0800];
    S2636    s2636[3];
    uint8_t  flag_bank;
    uint8_t  char_bank_mode;
    uint16_t char_ram_page_start;
    uint8_t  scroll_reg;
    uint8_t  collision;
    uint8_t  video_fx;
    uint8_t  stars_on;
    uint16_t stars_scroll;
    uint8_t  in_vblank;
} HunchbakHwBlob;

static int drv_load_roms(const char *rom_dir) {
    if (!hunchbak_load_roms(&g_hw, rom_dir)) {
        return 0;
    }
    hunchbak_video_init(&g_hw);
    return 1;
}

static void drv_reset_s2650(S2650CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    hunchbak_audio_bind(&g_audio);
    hunchbak_audio_reset(&g_audio, g_hw.audio_rom, g_hw.speech_rom, g_hw.speech_data);
    hunchbak_hw_reset(&g_hw, cpu, cfg, missing_path);
}

static void drv_apply_config(const DkongConfig *cfg) {
    hunchbak_hw_apply_config(&g_hw, cfg);
}

static void drv_set_inputs(const GameInputs *in) {
    hunchbak_hw_set_inputs(&g_hw, in);
}

static void drv_run_frame_s2650(S2650CPU *cpu, uint64_t target_cycles) {
    uint64_t active_end = (target_cycles > HUNCHBAK_VBLANK_CYC)
                        ? (target_cycles - HUNCHBAK_VBLANK_CYC)
                        : target_cycles;

    /* Active display period */
    g_hw.in_vblank = 0u;
    if (cpu->cycles < active_end && !cpu->stop) {
        game_s2650_run(cpu, active_end);
    }
    hunchbak_audio_catchup(cpu->cycles);

    /* VBlank start: render screen & update hardware collisions before VBlank IRQ */
    hunchbak_video_render(&g_hw);
    g_hw.stars_scroll = (uint16_t)((g_hw.stars_scroll + 1u) % 480u);
    g_hw.in_vblank = 1u;
    s2650_set_irq(cpu, 1);

    /* VBlank slice (2.5 ms @ 1.78977 MHz) */
    if (cpu->cycles < target_cycles && !cpu->stop) {
        game_s2650_run(cpu, target_cycles);
    }
    hunchbak_audio_catchup(cpu->cycles);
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
    return sizeof(HunchbakHwBlob) + hunchbak_audio_state_size();
}

static int drv_save_state(void *dst, size_t cap) {
    size_t need = drv_state_size();
    if (cap < need) {
        return 0;
    }
    HunchbakHwBlob hb;
    memset(&hb, 0, sizeof(hb));
    memcpy(hb.sys_ram, g_hw.sys_ram, sizeof(hb.sys_ram));
    memcpy(hb.video_ram, g_hw.video_ram, sizeof(hb.video_ram));
    memcpy(hb.color_ram, g_hw.color_ram, sizeof(hb.color_ram));
    memcpy(hb.bullet_ram, g_hw.bullet_ram, sizeof(hb.bullet_ram));
    memcpy(hb.palette_ram, g_hw.palette_ram, sizeof(hb.palette_ram));
    memcpy(hb.char_ram, g_hw.char_ram, sizeof(hb.char_ram));
    memcpy(hb.s2636, g_hw.s2636, sizeof(hb.s2636));
    hb.flag_bank           = g_hw.flag_bank;
    hb.char_bank_mode      = g_hw.char_bank_mode;
    hb.char_ram_page_start = g_hw.char_ram_page_start;
    hb.scroll_reg          = g_hw.scroll_reg;
    hb.collision           = g_hw.collision;
    hb.video_fx            = g_hw.video_fx;
    hb.stars_on            = g_hw.stars_on;
    hb.stars_scroll        = g_hw.stars_scroll;
    hb.in_vblank           = g_hw.in_vblank;

    uint8_t *p = (uint8_t *)dst;
    memcpy(p, &hb, sizeof(hb));
    return hunchbak_audio_save_state(&g_audio, p + sizeof(hb), cap - sizeof(hb));
}

static int drv_load_state_s2650(S2650CPU *cpu, const DkongConfig *cfg,
                                const char *missing_path,
                                const void *src, size_t size) {
    if (size < drv_state_size()) {
        return 0;
    }
    const uint8_t *p = (const uint8_t *)src;
    HunchbakHwBlob hb;
    memcpy(&hb, p, sizeof(hb));

    memcpy(g_hw.sys_ram, hb.sys_ram, sizeof(hb.sys_ram));
    memcpy(g_hw.video_ram, hb.video_ram, sizeof(hb.video_ram));
    memcpy(g_hw.color_ram, hb.color_ram, sizeof(hb.color_ram));
    memcpy(g_hw.bullet_ram, hb.bullet_ram, sizeof(hb.bullet_ram));
    memcpy(g_hw.palette_ram, hb.palette_ram, sizeof(hb.palette_ram));
    memcpy(g_hw.char_ram, hb.char_ram, sizeof(hb.char_ram));
    memcpy(g_hw.s2636, hb.s2636, sizeof(hb.s2636));
    g_hw.flag_bank           = hb.flag_bank;
    g_hw.char_bank_mode      = hb.char_bank_mode;
    g_hw.char_ram_page_start = hb.char_ram_page_start;
    g_hw.scroll_reg          = hb.scroll_reg;
    g_hw.collision           = hb.collision;
    g_hw.video_fx            = hb.video_fx;
    g_hw.stars_on            = hb.stars_on;
    g_hw.stars_scroll        = hb.stars_scroll;
    g_hw.in_vblank           = hb.in_vblank;

    hunchbak_hw_apply_config(&g_hw, cfg);
    hunchbak_hw_rebind(&g_hw, cpu, missing_path);
    hunchbak_audio_bind(&g_audio);
    return hunchbak_audio_load_state(&g_audio, g_hw.audio_rom, g_hw.speech_rom,
                                     g_hw.speech_data, p + sizeof(hb), size - sizeof(hb));
}

static void drv_print_test_stats(uint64_t frames, double elapsed) {
    printf("[STATS] frames=%llu (%.2fs) | irq=%llu | cmd=%llu | col_r=%llu | "
           "aud_irq=%llu dac8=%llu dac4=%llu trig=%llu snd_miss=%d(0x%04X) | "
           "sp_cmd=%llu sp_miss=%d(0x%04X) tms_trig=%llu tms_samp=%llu | peak=%d\n",
           (unsigned long long)frames, elapsed,
           (unsigned long long)g_hw.irq_count,
           (unsigned long long)g_hw.audio_cmds,
           (unsigned long long)g_hw.collision_reads,
           (unsigned long long)g_audio.audio_irqs,
           (unsigned long long)g_audio.dac8_writes,
           (unsigned long long)g_audio.dac4_writes,
           (unsigned long long)g_audio.trig_writes,
           g_audio.audio_cpu.missing_hit, (unsigned)g_audio.audio_cpu.missing_pc,
           (unsigned long long)g_audio.speech_cmds,
           g_audio.speech_cpu.missing_hit, (unsigned)g_audio.speech_cpu.missing_pc,
           (unsigned long long)g_audio.tms.speak_triggers,
           (unsigned long long)g_audio.tms.active_samples,
           (int)g_audio.peak_sample);
}

static const GameDriver g_hunchbak_driver = {
    .id                = "hunchbak",
    .title             = "Hunchback (set 1)",
    .default_cfg       = "games/hunchbak/hunchbak.cfg",
    .default_rom_dir   = "rom/hunchbak",
    .default_missing   = "faltantes_hunchbak.txt",
    .default_quicksave = "quicksave_hunchbak.bin",
    .default_shot      = "screenshot_hunchbak.ppm",

    .fb_w              = HUNCHBAK_FB_W,
    .fb_h              = HUNCHBAK_FB_H,
    .target_hz         = HUNCHBAK_FPS,
    .cycles_per_frame  = HUNCHBAK_CYC_PER_FRAME,
    .state_magic       = HUNCHBAK_STATE_MAGIC,
    .state_version     = HUNCHBAK_STATE_VERSION,

    .load_roms         = drv_load_roms,
    .apply_config      = drv_apply_config,
    .set_inputs        = drv_set_inputs,

    .audio_open          = hunchbak_audio_open,
    .audio_close         = hunchbak_audio_close,
    .audio_set_muted     = hunchbak_audio_set_muted,
    .audio_is_muted      = hunchbak_audio_is_muted,
    .audio_clear_buffers = hunchbak_audio_clear_buffers,
    .audio_catchup       = hunchbak_audio_catchup,
    .audio_submit        = hunchbak_audio_submit,
    .audio_set_speed     = hunchbak_audio_set_speed,

    .get_framebuffer   = hunchbak_video_framebuffer,
    .save_ppm          = hunchbak_video_save_ppm,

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
    return &g_hunchbak_driver;
}

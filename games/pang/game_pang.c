#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

#define PANG_STATE_MAGIC   0x474E4150u /* "PANG" little-endian */
#define PANG_STATE_VERSION 1u

typedef struct {
    uint8_t       ram[0x2000]; /* 0xE000..0xFFFF work RAM / NVRAM */
    PangHW        hw;
    PangAudioSave audio;
} PangStateBlob;

static PangHW     g_hw;
static PangVideo  g_video;
static PangAudio  g_audio;
static Z80CPU    *g_last_cpu = NULL;

static int pang_load_roms(const char *rom_dir) {
    if (!pang_hw_load_roms(rom_dir)) return 0;
    if (!pang_video_load_roms(&g_video, rom_dir)) return 0;
    if (!pang_audio_load_roms(&g_audio, rom_dir)) return 0;
    return 1;
}

static void pang_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    (void)cfg;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    z80_reset(cpu);
    cpu->im = 1u;
    cpu->irq_vec = 0x0038u;

    pang_hw_init(&g_hw);
    pang_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    pang_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void pang_apply_config(const DkongConfig *cfg) {
    (void)cfg; /* Pang uses 93C46 EEPROM instead of hardware DIP switches */
}

static void pang_set_inputs(const GameInputs *in) {
    /* Active-low inputs matching MAME mitchell.cpp INPUT_PORTS_START( pang ) */
    uint8_t in0 = 0xFFu;
    uint8_t in1 = 0xFFu;

    if (in) {
        if (in->start2) in0 &= (uint8_t)~0x02u;
        if (in->start1) in0 &= (uint8_t)~0x08u;

        if (in->coin && !g_hw.coin_prev) {
            g_hw.coin_pulse = 3u;
        }
        g_hw.coin_prev = in->coin ? 1u : 0u;
        if (g_hw.coin_pulse > 0u) {
            in0 &= (uint8_t)~0x80u; /* Coin 1 */
            g_hw.coin_pulse--;
        }

        if (in->button2) in1 &= (uint8_t)~0x04u;
        if (in->jump)    in1 &= (uint8_t)~0x08u; /* Button 1: Shoot */
        if (in->right)   in1 &= (uint8_t)~0x10u;
        if (in->left)    in1 &= (uint8_t)~0x20u;
        if (in->down)    in1 &= (uint8_t)~0x40u;
        if (in->up)      in1 &= (uint8_t)~0x80u;
    }

    g_hw.in0 = in0;
    g_hw.in1 = in1;
    g_hw.in2 = 0xFFu;
}

static void pang_run_frame(Z80CPU *cpu, uint64_t target_cycles) {
    g_last_cpu = cpu;
    pang_hw_step_frame(cpu, &g_hw, target_cycles);
}

static void pang_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* Scanline 0 & 240 IRQs driven by pang_hw_step_frame */
}

static void pang_render_frame(const Z80CPU *cpu) {
    (void)cpu;
    pang_video_render_frame(&g_video, &g_hw);
}

static const uint32_t *pang_get_framebuffer(void) {
    return g_video.fb;
}

static int pang_save_ppm(const char *path) {
    return pang_video_save_ppm(&g_video, path);
}

static size_t pang_state_size(void) {
    return sizeof(PangStateBlob);
}

static int pang_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(PangStateBlob)) {
        return 0;
    }
    PangStateBlob *st = (PangStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, &g_last_cpu->mem[0xE000], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    pang_audio_save(&g_audio, &st->audio);
    return 1;
}

static int pang_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                           const void *src, size_t size) {
    (void)cfg;
    if (size != sizeof(PangStateBlob)) {
        return 0;
    }
    const PangStateBlob *st = (const PangStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0xE000], st->ram, sizeof(st->ram));

    g_hw = st->hw;
    g_hw.in0 = 0xFFu;
    g_hw.in1 = 0xFFu;
    g_hw.in2 = 0xFFu;
    g_hw.coin_prev = 0u;
    g_hw.coin_pulse = 0u;
    pang_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    pang_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void pang_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu bnk=%llu ym=%llu oki=%llu ee=%llu wo=%d peak=%d",
           (unsigned long long)g_hw.main_irqs,
           (unsigned long long)g_hw.bank_switches,
           (unsigned long long)g_hw.ym_writes,
           (unsigned long long)g_hw.oki_writes,
           (unsigned long long)g_hw.eeprom_ops,
           pang_audio_is_open(),
           (int)g_audio.peak_sample);
}

static const GameDriver g_pang_driver = {
    .id                  = "pang",
    .title               = "Pang (World, Mitchell 1989)",
    .default_cfg         = "games/pang/pang.cfg",
    .default_rom_dir     = "rom/pang",
    .default_missing     = "faltantes_pang.txt",
    .default_quicksave   = "quicksave_pang.bin",
    .default_shot        = "screenshot_pang.ppm",
    .fb_w                = PANG_FB_W,
    .fb_h                = PANG_FB_H,
    .target_hz           = PANG_TARGET_HZ,
    .cycles_per_frame    = PANG_CYCLES_PER_FRAME,
    .state_magic         = PANG_STATE_MAGIC,
    .state_version       = PANG_STATE_VERSION,
    .load_roms           = pang_load_roms,
    .reset               = pang_reset,
    .apply_config        = pang_apply_config,
    .set_inputs          = pang_set_inputs,
    .on_vblank           = pang_on_vblank,
    .audio_open          = pang_audio_open,
    .audio_close         = pang_audio_close,
    .audio_set_muted     = pang_audio_set_muted,
    .audio_is_muted      = pang_audio_is_muted,
    .audio_clear_buffers = pang_audio_clear_buffers,
    .audio_catchup       = pang_audio_catchup,
    .audio_submit        = pang_audio_submit,
    .audio_set_speed     = pang_audio_set_speed,
    .render_frame        = pang_render_frame,
    .get_framebuffer     = pang_get_framebuffer,
    .save_ppm            = pang_save_ppm,
    .state_size          = pang_state_size,
    .save_state          = pang_save_state,
    .load_state          = pang_load_state,
    .print_test_stats    = pang_print_test_stats,
    .num_buttons         = 1,
    .btn1_label          = "Shoot",
    .has_difficulty      = 0,
    .has_overclock       = 0,
    .run_frame_z80       = pang_run_frame,
};

const GameDriver *game_get_driver(void) {
    return &g_pang_driver;
}

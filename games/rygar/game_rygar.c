#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Rygar (Tecmo 1986) timing from MAME src/mame/tecmo/tecmo.cpp:
 *   XTAL = 24.0 MHz, Main Z80B = XTAL / 4 = 6.0 MHz
 *   HTOTAL = 384, VTOTAL = 264 -> 59.185606 Hz
 *   101,376 Z80 cycles/frame
 */
#define RYGAR_TARGET_HZ     (6000000.0 / (384.0 * 264.0))
#define RYGAR_STATE_MAGIC   0x52414752u /* "RGAR" little-endian */
#define RYGAR_STATE_VERSION 1u

typedef struct {
    uint8_t        ram[0x3000]; /* 0xC000..0xEFFF (work, tx, fg, bg, sprites, palette) */
    RygarHW        hw;
    RygarAudioSave audio;
} RygarStateBlob;

static uint8_t    g_fixed_rom[0xC000]; /* 5.5p (32 KB) + cpu_5m.bin (16 KB) */
static RygarHW    g_hw;
static RygarVideo g_video;
static RygarAudio g_audio;
static Z80CPU    *g_last_cpu = NULL;

static uint8_t rygar_dswa_from_cfg(const DkongConfig *cfg) {
    /* DSWA (SW1, MAME tecmo.cpp:794-815, active-high):
     *   bits 0-1: Coin A (0x00=1C/1C, 0x01=2C/1C, 0x02=1C/2C, 0x03=1C/3C)
     *   bits 2-3: Coin B (0x00=1C/1C)
     *   bits 4-5: Lives  (0x30=2, 0x00=3, 0x10=4, 0x20=5)
     *   bit 6:    Cabinet (0x40=Upright, 0x00=Cocktail)
     */
    if (!cfg) {
        return 0x40u;
    }
    uint8_t v = 0x40u; /* Upright */
    switch (cfg->coinage) {
        case 1:  v |= 0x01u; break; /* 2C_1C */
        case 5:  v |= 0x02u; break; /* 1C_2C */
        case 6:  v |= 0x03u; break; /* 1C_3C */
        default: v |= 0x00u; break; /* 1C_1C */
    }
    switch (cfg->lives) {
        case 2:  v |= 0x30u; break;
        case 4:  v |= 0x10u; break;
        case 5:  v |= 0x20u; break;
        default: v |= 0x00u; break; /* 3 lives */
    }
    return v;
}

static uint8_t rygar_dswb_from_cfg(const DkongConfig *cfg) {
    /* DSWB (SW2, MAME tecmo.cpp:817-836, active-high):
     *   bits 0-1: Bonus Life (0x00=50k/200k/500k, 0x01=100k/300k/600k, 0x02=200k/500k, 0x03=100k)
     *   bits 4-5: Difficulty (0x00=Normal, 0x10=Hard, 0x20=Harder, 0x30=Hardest)
     *   bit 6:    2P Can Start Anytime (0x00=No)
     *   bit 7:    Allow Continue (0x80=Yes)
     */
    if (!cfg) {
        return 0x80u;
    }
    uint8_t v = 0x80u; /* Allow Continue Yes */
    if (cfg->bonus >= 200000)      v |= 0x02u;
    else if (cfg->bonus >= 100000) v |= 0x01u;
    else                           v |= 0x00u;
    switch (cfg->difficulty) {
        case 0:  v |= 0x00u; break; /* Normal */
        case 1:  v |= 0x10u; break; /* Hard */
        case 2:  v |= 0x20u; break; /* Harder */
        case 3:  v |= 0x30u; break; /* Hardest */
        default: v |= 0x00u; break;
    }
    return v;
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

static int rygar_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "5.5p",       &g_fixed_rom[0x0000], 0x8000u)) return 0;
    if (!load_rom_exact(rom_dir, "cpu_5m.bin", &g_fixed_rom[0x8000], 0x4000u)) return 0;
    if (!rygar_hw_load_roms(rom_dir)) return 0;
    if (!rygar_video_load_roms(&g_video, rom_dir)) return 0;
    if (!rygar_audio_load_roms(&g_audio, rom_dir)) return 0;
    rygar_audio_bind(&g_audio);
    return 1;
}

static void rygar_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_fixed_rom, sizeof(g_fixed_rom));
    z80_reset(cpu);

    rygar_hw_init(&g_hw);
    g_hw.dswa = rygar_dswa_from_cfg(cfg);
    g_hw.dswb = rygar_dswb_from_cfg(cfg);
    rygar_audio_bind(&g_audio);
    rygar_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    rygar_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void rygar_apply_config(const DkongConfig *cfg) {
    g_hw.dswa = rygar_dswa_from_cfg(cfg);
    g_hw.dswb = rygar_dswb_from_cfg(cfg);
}

static void rygar_set_inputs(const GameInputs *in) {
    /* Active-high inputs matching MAME tecmo.cpp:780-793 */
    uint8_t joy1 = 0u;
    uint8_t btns = 0u;
    uint8_t sys0 = 0u;

    if (in) {
        if (in->left)    joy1 |= 0x01u;
        if (in->right)   joy1 |= 0x02u;
        if (in->down)    joy1 |= 0x04u;
        if (in->up)      joy1 |= 0x08u;
        if (in->jump)    btns |= 0x01u; /* Button 1: Attack / Diskarmor */
        if (in->button2) btns |= 0x02u; /* Button 2: Jump */
        if (in->start2)  sys0 |= 0x01u;
        if (in->start1)  sys0 |= 0x02u;

        if (in->coin && !g_hw.coin_prev) {
            g_hw.coin_pulse = 3u;
        }
        g_hw.coin_prev = in->coin ? 1u : 0u;
        if (g_hw.coin_pulse > 0u) {
            sys0 |= 0x08u;
            g_hw.coin_pulse--;
        }
    }

    g_hw.joy1     = joy1;
    g_hw.buttons1 = btns;
    g_hw.sys0     = sys0;
}

static void rygar_run_frame(Z80CPU *cpu, uint64_t target_cycles) {
    rygar_hw_step_frame(cpu, &g_hw, target_cycles);
}

static void rygar_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* Scanline 240 IRQ driven by rygar_hw_step_frame */
}

static void rygar_render_frame(const Z80CPU *cpu) {
    rygar_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *rygar_get_framebuffer(void) {
    return g_video.fb;
}

static int rygar_save_ppm(const char *path) {
    return rygar_video_save_ppm(&g_video, path);
}

static size_t rygar_state_size(void) {
    return sizeof(RygarStateBlob);
}

static int rygar_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(RygarStateBlob)) {
        return 0;
    }
    RygarStateBlob *st = (RygarStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, &g_last_cpu->mem[0xC000], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    rygar_audio_save(&g_audio, &st->audio);
    return 1;
}

static int rygar_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                            const void *src, size_t size) {
    if (size != sizeof(RygarStateBlob)) {
        return 0;
    }
    const RygarStateBlob *st = (const RygarStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_fixed_rom, sizeof(g_fixed_rom));
    memcpy(&cpu->mem[0xC000], st->ram, sizeof(st->ram));

    g_hw = st->hw;
    g_hw.dswa = rygar_dswa_from_cfg(cfg);
    g_hw.dswb = rygar_dswb_from_cfg(cfg);
    g_hw.joy1 = 0u;
    g_hw.buttons1 = 0u;
    g_hw.sys0 = 0u;
    g_hw.coin_prev = 0u;
    g_hw.coin_pulse = 0u;
    rygar_audio_bind(&g_audio);
    rygar_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    rygar_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void rygar_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
#ifdef _WIN32
    int aopen = g_audio.waveout_open;
#else
    int aopen = 0;
#endif
    printf("irq=%llu bnk=%llu | snd_nmi=%llu snd_irq=%llu ym_wr=%llu adpcm_st=%llu peak=%d snd_miss=%llu audio_open=%d",
           (unsigned long long)g_hw.main_irqs,
           (unsigned long long)g_hw.bank_switches,
           (unsigned long long)g_audio.snd_nmis,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.ym_writes,
           (unsigned long long)g_audio.adpcm_starts,
           (int)g_audio.peak_sample,
           (unsigned long long)g_audio.snd_missing,
           aopen);
}

static const GameDriver g_rygar_driver = {
    .id                  = "rygar",
    .title               = "Rygar (US set 1)",
    .default_cfg         = "games/rygar/rygar.cfg",
    .default_rom_dir     = "rom/rygar",
    .default_missing     = "faltantes_rygar.txt",
    .default_quicksave   = "quicksave_rygar.bin",
    .default_shot        = "screenshot_rygar.ppm",
    .fb_w                = RYGAR_FB_W,
    .fb_h                = RYGAR_FB_H,
    .target_hz           = RYGAR_TARGET_HZ,
    .cycles_per_frame    = RYGAR_CYCLES_PER_FRAME,
    .state_magic         = RYGAR_STATE_MAGIC,
    .state_version       = RYGAR_STATE_VERSION,
    .load_roms           = rygar_load_roms,
    .reset               = rygar_reset,
    .apply_config        = rygar_apply_config,
    .set_inputs          = rygar_set_inputs,
    .on_vblank           = rygar_on_vblank,
    .audio_open          = rygar_audio_open,
    .audio_close         = rygar_audio_close,
    .audio_set_muted     = rygar_audio_set_muted,
    .audio_is_muted      = rygar_audio_is_muted,
    .audio_clear_buffers = rygar_audio_clear_buffers,
    .audio_catchup       = rygar_audio_catchup,
    .audio_submit        = rygar_audio_submit,
    .audio_set_speed     = rygar_audio_set_speed,
    .render_frame        = rygar_render_frame,
    .get_framebuffer     = rygar_get_framebuffer,
    .save_ppm            = rygar_save_ppm,
    .state_size          = rygar_state_size,
    .save_state          = rygar_save_state,
    .load_state          = rygar_load_state,
    .print_test_stats    = rygar_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "Attack / Diskarmor",
    .btn2_label          = "Jump",
    .has_difficulty      = 1,
    .has_overclock       = 0,
    .run_frame_z80       = rygar_run_frame,
};

const GameDriver *game_get_driver(void) {
    return &g_rygar_driver;
}

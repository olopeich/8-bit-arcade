#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Hyper Dyne Side Arms timing from MAME src/mame/capcom/sidearms.cpp:
 *   XTAL = 16.0 MHz, Z80 = XTAL / 2 = 8.0 MHz
 *   HTOTAL = 512, VTOTAL = 256 -> 61.03515625 Hz
 *   131,072 Z80 cycles/frame
 */
#define SIDEARMS_TARGET_HZ     (8000000.0 / (512.0 * 256.0))
#define SIDEARMS_STATE_MAGIC   0x534D5241u /* "ARMS" little-endian */
#define SIDEARMS_STATE_VERSION 1u

typedef struct {
    uint8_t           pal[0x0800]; /* 0xC000..0xC7FF (palette low + ext) */
    uint8_t           ram[0x3000]; /* 0xD000..0xFFFF (FG VRAM, color RAM, work RAM, sprite RAM) */
    SidearmsHW        hw;
    SidearmsAudioSave audio;
} SidearmsStateBlob;

static uint8_t       g_fixed_rom[0x8000]; /* sa03.bin (32 KB fixed Z80 ROM) */
static SidearmsHW    g_hw;
static SidearmsVideo g_video;
static SidearmsAudio g_audio;
static Z80CPU       *g_last_cpu = NULL;

static uint8_t sidearms_dsw0_from_cfg(const DkongConfig *cfg) {
    /* DSW0 (SW1, MAME sidearms.cpp:752-772):
     *   bits 0-2: Difficulty (0x07=0 Easiest .. 0x04=3 Normal .. 0x00=7 Hardest)
     *   bit 3:    Lives (0x08=3, 0x00=5)
     *   bits 4-5: Bonus Life (0x30=100k, 0x20=100k/100k, 0x10=150k/150k, 0x00=200k/200k)
     *   bit 6:    Flip Screen (0x40=Off)
     *   bit 7:    Service (0x80=Off)
     */
    if (!cfg) {
        return 0xFCu;
    }
    uint8_t v = 0xC0u; /* Flip Off, Service Off */
    switch (cfg->difficulty) {
        case 0:  v |= 0x06u; break; /* Easy (1) */
        case 1:  v |= 0x04u; break; /* Normal (3) */
        case 2:  v |= 0x02u; break; /* Hard (5) */
        case 3:  v |= 0x00u; break; /* Hardest (7) */
        default: v |= 0x04u; break;
    }
    if (cfg->lives <= 3) {
        v |= 0x08u; /* 3 lives */
    }
    if (cfg->bonus <= 100000)      v |= 0x30u;
    else if (cfg->bonus <= 150000) v |= 0x10u;
    else                           v |= 0x00u;
    return v;
}

static uint8_t sidearms_dsw1_from_cfg(const DkongConfig *cfg) {
    /* DSW1 (SW2, MAME sidearms.cpp:774-797):
     *   bits 0-2: Coin A (0x07=1C/1C, 0x02=2C/1C, 0x01=3C/1C, 0x00=4C/1C, 0x06=1C/2C, 0x05=1C/3C, 0x04=1C/4C)
     *   bits 3-5: Coin B (0x38=1C/1C)
     *   bit 6:    Allow Continue (0x40=Yes)
     *   bit 7:    Demo Sounds (0x80=On)
     */
    if (!cfg) {
        return 0xFFu;
    }
    uint8_t v = 0xF8u; /* Coin B 1C/1C, Allow Continue Yes, Demo Sounds On */
    switch (cfg->coinage) {
        case 0:  v |= 0x07u; break; /* 1C_1C */
        case 1:  v |= 0x02u; break; /* 2C_1C */
        case 2:  v |= 0x01u; break; /* 3C_1C */
        case 3:  v |= 0x00u; break; /* 4C_1C */
        case 5:  v |= 0x06u; break; /* 1C_2C */
        case 6:  v |= 0x05u; break; /* 1C_3C */
        case 7:  v |= 0x04u; break; /* 1C_4C */
        default: v |= 0x07u; break;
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

static int sidearms_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "sa03.bin", g_fixed_rom, sizeof(g_fixed_rom))) return 0;
    if (!sidearms_hw_load_roms(rom_dir)) return 0;
    if (!sidearms_video_load_roms(&g_video, rom_dir)) return 0;
    if (!sidearms_audio_load_roms(&g_audio, rom_dir)) return 0;
    sidearms_audio_bind(&g_audio);
    return 1;
}

static void sidearms_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_fixed_rom, sizeof(g_fixed_rom));
    z80_reset(cpu);

    sidearms_hw_init(&g_hw);
    g_hw.dsw0 = sidearms_dsw0_from_cfg(cfg);
    g_hw.dsw1 = sidearms_dsw1_from_cfg(cfg);
    g_hw.dsw2 = 0xFFu;
    sidearms_audio_bind(&g_audio);
    sidearms_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    sidearms_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void sidearms_apply_config(const DkongConfig *cfg) {
    g_hw.dsw0 = sidearms_dsw0_from_cfg(cfg);
    g_hw.dsw1 = sidearms_dsw1_from_cfg(cfg);
}

static void sidearms_set_inputs(const GameInputs *in) {
    /* Active-low inputs matching MAME sidearms.cpp:720-750 */
    uint8_t in0 = 0xF7u; /* bit 3 (vblank) masked out in sidearms_mem_r */
    uint8_t in1 = 0xFFu;

    if (in) {
        if (in->start1) in0 &= (uint8_t)~0x01u;
        if (in->start2) in0 &= (uint8_t)~0x02u;

        if (in->coin && !g_hw.coin_prev) {
            g_hw.coin_pulse = 3u;
        }
        g_hw.coin_prev = in->coin ? 1u : 0u;
        if (g_hw.coin_pulse > 0u) {
            in0 &= (uint8_t)~0x40u;
            g_hw.coin_pulse--;
        }

        if (in->right)   in1 &= (uint8_t)~0x01u;
        if (in->left)    in1 &= (uint8_t)~0x02u;
        if (in->down)    in1 &= (uint8_t)~0x04u;
        if (in->up)      in1 &= (uint8_t)~0x08u;
        if (in->jump)    in1 &= (uint8_t)~0x10u; /* Button 1: Shoot Left */
        if (in->button2) in1 &= (uint8_t)~0x20u; /* Button 2: Shoot Right */
        if (in->button3) in1 &= (uint8_t)~0x40u; /* Button 3: Weapon */
    }

    g_hw.in0 = in0;
    g_hw.in1 = in1;
    g_hw.in2 = 0xFFu;
}

static void sidearms_run_frame(Z80CPU *cpu, uint64_t target_cycles) {
    sidearms_hw_step_frame(cpu, &g_hw, target_cycles);
}

static void sidearms_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* Scanline 112 & 240 IRQs driven by sidearms_hw_step_frame */
}

static void sidearms_render_frame(const Z80CPU *cpu) {
    sidearms_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *sidearms_get_framebuffer(void) {
    return g_video.fb;
}

static int sidearms_save_ppm(const char *path) {
    return sidearms_video_save_ppm(&g_video, path);
}

static size_t sidearms_state_size(void) {
    return sizeof(SidearmsStateBlob);
}

static int sidearms_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(SidearmsStateBlob)) {
        return 0;
    }
    SidearmsStateBlob *st = (SidearmsStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->pal, &g_last_cpu->mem[0xC000], sizeof(st->pal));
    memcpy(st->ram, &g_last_cpu->mem[0xD000], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    sidearms_audio_save(&g_audio, &st->audio);
    return 1;
}

static int sidearms_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(SidearmsStateBlob)) {
        return 0;
    }
    const SidearmsStateBlob *st = (const SidearmsStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_fixed_rom, sizeof(g_fixed_rom));
    memcpy(&cpu->mem[0xC000], st->pal, sizeof(st->pal));
    memcpy(&cpu->mem[0xD000], st->ram, sizeof(st->ram));

    g_hw = st->hw;
    g_hw.dsw0 = sidearms_dsw0_from_cfg(cfg);
    g_hw.dsw1 = sidearms_dsw1_from_cfg(cfg);
    g_hw.dsw2 = 0xFFu;
    g_hw.in0 = 0xF7u;
    g_hw.in1 = 0xFFu;
    g_hw.in2 = 0xFFu;
    g_hw.coin_prev = 0u;
    g_hw.coin_pulse = 0u;
    sidearms_audio_bind(&g_audio);
    sidearms_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    sidearms_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void sidearms_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
#ifdef _WIN32
    int aopen = g_audio.waveout_open;
#else
    int aopen = 0;
#endif
    printf("irq=%llu dma=%llu bnk=%llu | snd_irq=%llu ym0_wr=%llu ym1_wr=%llu peak=%d snd_miss=%llu audio_open=%d",
           (unsigned long long)g_hw.main_irqs,
           (unsigned long long)g_hw.spr_dma_count,
           (unsigned long long)g_hw.bank_switches,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.ym[0].reg_writes,
           (unsigned long long)g_audio.ym[1].reg_writes,
           (int)g_audio.peak_sample,
           (unsigned long long)g_audio.snd_missing,
           aopen);
}

static const GameDriver g_sidearms_driver = {
    .id                  = "sidearms",
    .title               = "Hyper Dyne Side Arms (World, 861129)",
    .default_cfg         = "games/sidearms/sidearms.cfg",
    .default_rom_dir     = "rom/sidearms",
    .default_missing     = "faltantes_sidearms.txt",
    .default_quicksave   = "quicksave_sidearms.bin",
    .default_shot        = "screenshot_sidearms.ppm",
    .fb_w                = SIDEARMS_FB_W,
    .fb_h                = SIDEARMS_FB_H,
    .target_hz           = SIDEARMS_TARGET_HZ,
    .cycles_per_frame    = SIDEARMS_CYCLES_PER_FRAME,
    .state_magic         = SIDEARMS_STATE_MAGIC,
    .state_version       = SIDEARMS_STATE_VERSION,
    .load_roms           = sidearms_load_roms,
    .reset               = sidearms_reset,
    .apply_config        = sidearms_apply_config,
    .set_inputs          = sidearms_set_inputs,
    .on_vblank           = sidearms_on_vblank,
    .audio_open          = sidearms_audio_open,
    .audio_close         = sidearms_audio_close,
    .audio_set_muted     = sidearms_audio_set_muted,
    .audio_is_muted      = sidearms_audio_is_muted,
    .audio_clear_buffers = sidearms_audio_clear_buffers,
    .audio_catchup       = sidearms_audio_catchup,
    .audio_submit        = sidearms_audio_submit,
    .audio_set_speed     = sidearms_audio_set_speed,
    .render_frame        = sidearms_render_frame,
    .get_framebuffer     = sidearms_get_framebuffer,
    .save_ppm            = sidearms_save_ppm,
    .state_size          = sidearms_state_size,
    .save_state          = sidearms_save_state,
    .load_state          = sidearms_load_state,
    .print_test_stats    = sidearms_print_test_stats,
    .num_buttons         = 3,
    .btn1_label          = "Shoot Left",
    .btn2_label          = "Shoot Right",
    .btn3_label          = "Weapon",
    .has_difficulty      = 1,
    .has_overclock       = 0,
    .run_frame_z80       = sidearms_run_frame,
};

const GameDriver *game_get_driver(void) {
    return &g_sidearms_driver;
}

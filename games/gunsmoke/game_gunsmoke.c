#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Gun.Smoke timing from MAME src/mame/capcom/gunsmoke.cpp:
 *   XTAL = 12.0 MHz, Z80 = XTAL / 4 = 3.0 MHz
 *   HTOTAL = 384, VTOTAL = 262 -> 192 Z80 cycles/line, 50,304 cycles/frame
 *   Refresh = 6,000,000 / (384 * 262) = 59.63740458 Hz
 */
#define GUNSMOKE_TARGET_HZ     (3000000.0 / (192.0 * 262.0))
#define GUNSMOKE_STATE_MAGIC   0x4B4D5347u /* "GSMK" little-endian */
#define GUNSMOKE_STATE_VERSION 1u

typedef struct {
    uint8_t           vram[0x0800];   /* 0xD000..0xD7FF (FG videoram + colorram) */
    uint8_t           scroll[0x0003]; /* 0xD800..0xD802 (scrollx lo/hi + scrolly) */
    uint8_t           ram[0x2000];    /* 0xE000..0xFFFF (work RAM + sprite RAM) */
    GunsmokeHW        hw;
    GunsmokeAudioSave audio;
} GunsmokeStateBlob;

static uint8_t       g_fixed_rom[0x8000]; /* gs03.09n (32 KB fixed Z80 ROM) */
static GunsmokeHW    g_hw;
static GunsmokeVideo g_video;
static GunsmokeAudio g_audio;
static Z80CPU       *g_last_cpu = NULL;

static uint8_t gunsmoke_dsw1_from_cfg(const DkongConfig *cfg) {
    /* DSW1 (MAME gunsmoke.cpp:427-446):
     *   bits 0-1: Bonus Life (0x03=30K/100K/100K+, 0x01=30K/80K/80K+, 0x00=30K/100K/150K+, 0x02=30K/100K)
     *   bit 2:    Demo (0x04=On, 0x00=Off) — parent 'gunsmoke' set has NO Lives DIP
     *   bit 3:    Cabinet (0x00=Upright, 0x08=Cocktail)
     *   bits 4-5: Difficulty (0x20=Easy, 0x30=Normal, 0x10=Difficult, 0x00=Very Difficult)
     *   bit 6:    Freeze (0x40=Off)
     *   bit 7:    Service (0x80=Off)
     */
    if (!cfg) {
        return 0xF7u;
    }
    uint8_t v = 0xC4u; /* Service Off, Freeze Off, Upright, Demo On */
    if (cfg->bonus <= 80000)       v |= 0x01u;
    else if (cfg->bonus <= 100000) v |= 0x03u;
    else                           v |= 0x00u;

    switch (cfg->difficulty) {
        case 0:  v |= 0x20u; break; /* Easy */
        case 1:  v |= 0x30u; break; /* Normal */
        case 2:  v |= 0x10u; break; /* Difficult */
        case 3:  v |= 0x00u; break; /* Very Difficult */
        default: v |= 0x30u; break;
    }
    return v;
}

static uint8_t gunsmoke_dsw2_from_cfg(const DkongConfig *cfg) {
    /* DSW2 (MAME gunsmoke.cpp:448-474):
     *   bits 0-2: Coin A (0x07=1C/1C, 0x02=2C/1C, 0x01=3C/1C, 0x00=4C/1C, 0x06=1C/2C, 0x05=1C/3C, 0x04=1C/4C, 0x03=1C/6C)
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

static int gunsmoke_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "gs03.09n", g_fixed_rom, sizeof(g_fixed_rom))) return 0;
    if (!gunsmoke_hw_load_roms(rom_dir)) return 0;
    if (!gunsmoke_video_load_roms(&g_video, rom_dir)) return 0;
    if (!gunsmoke_audio_load_roms(&g_audio, rom_dir)) return 0;
    gunsmoke_audio_bind(&g_audio);
    return 1;
}

static void gunsmoke_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_fixed_rom, sizeof(g_fixed_rom));
    z80_reset(cpu);

    gunsmoke_hw_init(&g_hw);
    g_hw.dsw1 = gunsmoke_dsw1_from_cfg(cfg);
    g_hw.dsw2 = gunsmoke_dsw2_from_cfg(cfg);
    gunsmoke_audio_bind(&g_audio);
    gunsmoke_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    gunsmoke_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void gunsmoke_apply_config(const DkongConfig *cfg) {
    g_hw.dsw1 = gunsmoke_dsw1_from_cfg(cfg);
    g_hw.dsw2 = gunsmoke_dsw2_from_cfg(cfg);
}

static void gunsmoke_set_inputs(const GameInputs *in) {
    /* Active-low inputs matching MAME gunsmoke.cpp:397-425 */
    uint8_t sys = 0xF7u; /* bit 3 (vblank) masked in gunsmoke_mem_r */
    uint8_t p1  = 0xFFu;

    if (in) {
        if (in->start1) sys &= (uint8_t)~0x01u;
        if (in->start2) sys &= (uint8_t)~0x02u;

        if (in->coin && !g_hw.coin_prev) {
            g_hw.coin_pulse = 3u;
        }
        g_hw.coin_prev = in->coin ? 1u : 0u;
        if (g_hw.coin_pulse > 0u) {
            sys &= (uint8_t)~0x40u;
            g_hw.coin_pulse--;
        }

        if (in->right)   p1 &= (uint8_t)~0x01u;
        if (in->left)    p1 &= (uint8_t)~0x02u;
        if (in->down)    p1 &= (uint8_t)~0x04u;
        if (in->up)      p1 &= (uint8_t)~0x08u;
        if (in->jump)    p1 &= (uint8_t)~0x10u; /* Button 1: Shoot Left */
        if (in->button2) p1 &= (uint8_t)~0x20u; /* Button 2: Shoot Center */
        if (in->button3) p1 &= (uint8_t)~0x40u; /* Button 3: Shoot Right */
    }

    g_hw.sys = sys;
    g_hw.p1  = p1;
    g_hw.p2  = 0xFFu;
}

static void gunsmoke_run_frame(Z80CPU *cpu, uint64_t target_cycles) {
    gunsmoke_hw_step_frame(cpu, &g_hw, target_cycles);
}

static void gunsmoke_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* Scanline 240 VBlank IRQ & 4x/frame sound IRQs driven by gunsmoke_hw_step_frame */
}

static void gunsmoke_render_frame(const Z80CPU *cpu) {
    gunsmoke_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *gunsmoke_get_framebuffer(void) {
    return g_video.fb;
}

static int gunsmoke_save_ppm(const char *path) {
    return gunsmoke_video_save_ppm(&g_video, path);
}

static size_t gunsmoke_state_size(void) {
    return sizeof(GunsmokeStateBlob);
}

static int gunsmoke_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(GunsmokeStateBlob)) {
        return 0;
    }
    GunsmokeStateBlob *st = (GunsmokeStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->vram,   &g_last_cpu->mem[0xD000], sizeof(st->vram));
    memcpy(st->scroll, &g_last_cpu->mem[0xD800], sizeof(st->scroll));
    memcpy(st->ram,    &g_last_cpu->mem[0xE000], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    gunsmoke_audio_save(&g_audio, &st->audio);
    return 1;
}

static int gunsmoke_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(GunsmokeStateBlob)) {
        return 0;
    }
    const GunsmokeStateBlob *st = (const GunsmokeStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_fixed_rom, sizeof(g_fixed_rom));
    memcpy(&cpu->mem[0xD000], st->vram,   sizeof(st->vram));
    memcpy(&cpu->mem[0xD800], st->scroll, sizeof(st->scroll));
    memcpy(&cpu->mem[0xE000], st->ram,    sizeof(st->ram));

    g_hw = st->hw;
    g_hw.dsw1 = gunsmoke_dsw1_from_cfg(cfg);
    g_hw.dsw2 = gunsmoke_dsw2_from_cfg(cfg);
    g_hw.sys = 0xF7u;
    g_hw.p1  = 0xFFu;
    g_hw.p2  = 0xFFu;
    g_hw.coin_prev = 0u;
    g_hw.coin_pulse = 0u;
    gunsmoke_audio_bind(&g_audio);
    gunsmoke_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    gunsmoke_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void gunsmoke_print_test_stats(uint64_t frames, double elapsed) {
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

static const GameDriver g_gunsmoke_driver = {
    .id                  = "gunsmoke",
    .title               = "Gun.Smoke (World, 1985-11-15)",
    .default_cfg         = "games/gunsmoke/gunsmoke.cfg",
    .default_rom_dir     = "rom/gunsmoke",
    .default_missing     = "faltantes_gunsmoke.txt",
    .default_quicksave   = "quicksave_gunsmoke.bin",
    .default_shot        = "screenshot_gunsmoke.ppm",
    .fb_w                = GUNSMOKE_FB_W,
    .fb_h                = GUNSMOKE_FB_H,
    .target_hz           = GUNSMOKE_TARGET_HZ,
    .cycles_per_frame    = GUNSMOKE_CYCLES_PER_FRAME,
    .state_magic         = GUNSMOKE_STATE_MAGIC,
    .state_version       = GUNSMOKE_STATE_VERSION,
    .load_roms           = gunsmoke_load_roms,
    .reset               = gunsmoke_reset,
    .apply_config        = gunsmoke_apply_config,
    .set_inputs          = gunsmoke_set_inputs,
    .on_vblank           = gunsmoke_on_vblank,
    .audio_open          = gunsmoke_audio_open,
    .audio_close         = gunsmoke_audio_close,
    .audio_set_muted     = gunsmoke_audio_set_muted,
    .audio_is_muted      = gunsmoke_audio_is_muted,
    .audio_clear_buffers = gunsmoke_audio_clear_buffers,
    .audio_catchup       = gunsmoke_audio_catchup,
    .audio_submit        = gunsmoke_audio_submit,
    .audio_set_speed     = gunsmoke_audio_set_speed,
    .render_frame        = gunsmoke_render_frame,
    .get_framebuffer     = gunsmoke_get_framebuffer,
    .save_ppm            = gunsmoke_save_ppm,
    .state_size          = gunsmoke_state_size,
    .save_state          = gunsmoke_save_state,
    .load_state          = gunsmoke_load_state,
    .print_test_stats    = gunsmoke_print_test_stats,
    .num_buttons         = 3,
    .btn1_label          = "Shoot Left",
    .btn2_label          = "Shoot Center",
    .btn3_label          = "Shoot Right",
    .has_difficulty      = 1,
    .has_overclock       = 0,
    .run_frame_z80       = gunsmoke_run_frame,
};

const GameDriver *game_get_driver(void) {
    return &g_gunsmoke_driver;
}

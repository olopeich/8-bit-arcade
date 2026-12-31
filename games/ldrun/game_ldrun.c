#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Lode Runner (Irem M62) timing from MAME m62.cpp:931-942:
 *   Main Z80 = 24.0 MHz / 6 = 4.0 MHz
 *   Screen   = 24.0 MHz / 3 / (512 * 284) = 55.0176056 Hz
 */
#define LDRUN_TARGET_HZ     ((24000000.0 / 3.0) / (512.0 * 284.0))
#define LDRUN_STATE_MAGIC   0x52444C49u /* "ILDR" little-endian */
#define LDRUN_STATE_VERSION 1u

typedef struct {
    uint8_t        ram_d000[0x2000]; /* tileram + work RAM */
    LdrunHW        hw;
    LdrunAudioSave audio;
} LdrunStateBlob;

static uint8_t    g_main_rom[0x8000];
static LdrunHW    g_hw;
static LdrunVideo g_video;
static LdrunAudio g_audio;
static Z80CPU    *g_last_cpu = NULL;

static uint8_t ldrun_dsw1_from_cfg(const DkongConfig *cfg) {
    /* DSW1 (m62.cpp:495-507, iremipt.h:219-239, active-low):
     *   bit 0-1: Timer (0x03=Slow, 0x02=Medium, 0x01=Fast, 0x00=Fastest)
     *   bit 2-3: Lives (0x08=2, 0x0C=3, 0x04=4, 0x00=5)
     *   bit 4-7: Coinage Mode 1 (0xF0=1C_1C, 0xE0=2C_1C, 0xD0=3C_1C, 0xC0=4C_1C,
     *                            0xB0=5C_1C, 0x70=1C_2C, 0x60=1C_3C, 0x50=1C_4C)
     */
    if (!cfg) return 0xFFu;
    uint8_t v = 0u;
    switch (cfg->difficulty) {
        case 0:  v |= 0x03u; break; /* Slow */
        case 1:  v |= 0x02u; break; /* Medium */
        case 2:  v |= 0x01u; break; /* Fast */
        case 3:  v |= 0x00u; break; /* Fastest */
        default: v |= 0x03u; break;
    }
    switch (cfg->lives) {
        case 2:  v |= 0x08u; break;
        case 3:  v |= 0x0Cu; break;
        case 4:  v |= 0x04u; break;
        case 5:
        case 6:  v |= 0x00u; break;
        default: v |= 0x0Cu; break;
    }
    switch (cfg->coinage) {
        case 0:  v |= 0xF0u; break;
        case 1:  v |= 0xE0u; break;
        case 2:  v |= 0xD0u; break;
        case 3:  v |= 0xC0u; break;
        case 4:  v |= 0xB0u; break;
        case 5:  v |= 0x70u; break;
        case 6:  v |= 0x60u; break;
        case 7:  v |= 0x50u; break;
        default: v |= 0xF0u; break;
    }
    return v;
}

static uint8_t ldrun_dsw2_from_cfg(const DkongConfig *cfg) {
    /* DSW2 (m62.cpp:402-418, 484-493):
     *   bit 0: Flip Screen (1=Off)
     *   bit 1: Cabinet (0=Upright, 1=Cocktail)
     *   bit 2: Coin Mode (1=Mode 1)
     *   bit 3-5: Unknown/Cheats (111=Off)
     *   bit 6: Invulnerability (1=Off)
     *   bit 7: Service Mode (1=Off)
     */
    if (!cfg) return 0xFDu;
    uint8_t v = 0xFDu;
    if (cfg->cabinet == 0) v |= 0x02u; /* Cocktail */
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

static int ldrun_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "lr-a-4e", &g_main_rom[0x0000], 0x2000)) return 0;
    if (!load_rom_exact(rom_dir, "lr-a-4d", &g_main_rom[0x2000], 0x2000)) return 0;
    if (!load_rom_exact(rom_dir, "lr-a-4b", &g_main_rom[0x4000], 0x2000)) return 0;
    if (!load_rom_exact(rom_dir, "lr-a-4a", &g_main_rom[0x6000], 0x2000)) return 0;
    if (!ldrun_video_load_roms(&g_video, rom_dir)) return 0;
    if (!ldrun_audio_load_roms(&g_audio, rom_dir)) return 0;
    ldrun_audio_bind(&g_audio);
    return 1;
}

static void ldrun_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_main_rom, sizeof(g_main_rom));
    z80_reset(cpu);

    ldrun_hw_init(&g_hw);
    g_hw.dsw1 = ldrun_dsw1_from_cfg(cfg);
    g_hw.dsw2 = ldrun_dsw2_from_cfg(cfg);
    ldrun_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    ldrun_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void ldrun_apply_config(const DkongConfig *cfg) {
    g_hw.dsw1 = ldrun_dsw1_from_cfg(cfg);
    g_hw.dsw2 = ldrun_dsw2_from_cfg(cfg);
}

static void ldrun_set_inputs(const GameInputs *in) {
    /* Active-low inputs matching MAME m62.cpp:371-401 */
    uint8_t sys = 0xFFu;
    uint8_t p1  = 0xFFu;

    if (in) {
        if (in->start1) sys &= (uint8_t)~0x01u;
        if (in->start2) sys &= (uint8_t)~0x02u;

        if (in->coin && !g_hw.coin_prev) {
            g_hw.coin_pulse = 3u;
        }
        g_hw.coin_prev = in->coin ? 1u : 0u;
        if (g_hw.coin_pulse > 0u) {
            sys &= (uint8_t)~0x08u;
            g_hw.coin_pulse--;
        }

        if (in->right)   p1 &= (uint8_t)~0x01u;
        if (in->left)    p1 &= (uint8_t)~0x02u;
        if (in->down)    p1 &= (uint8_t)~0x04u;
        if (in->up)      p1 &= (uint8_t)~0x08u;
        if (in->button2) p1 &= (uint8_t)~0x20u; /* Button 2: Dig Right */
        if (in->jump)    p1 &= (uint8_t)~0x80u; /* Button 1: Dig Left */
    }

    g_hw.sys = sys;
    g_hw.p1  = p1;
    g_hw.p2  = 0xFFu;
}

static void ldrun_on_vblank(Z80CPU *cpu) {
    g_hw.main_irqs++;
    cpu->irq_vec = 0x0038u;
    cpu->irq_pending = 1u;
}

static void ldrun_render_frame(const Z80CPU *cpu) {
    ldrun_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *ldrun_get_framebuffer(void) {
    return g_video.fb;
}

static int ldrun_save_ppm(const char *path) {
    return ldrun_video_save_ppm(&g_video, path);
}

static size_t ldrun_state_size(void) {
    return sizeof(LdrunStateBlob);
}

static int ldrun_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(LdrunStateBlob)) {
        return 0;
    }
    LdrunStateBlob *st = (LdrunStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram_d000, &g_last_cpu->mem[0xD000], sizeof(st->ram_d000));
    st->hw = g_hw;
    st->hw.audio = NULL;
    ldrun_audio_save(&g_audio, &st->audio);
    return 1;
}

static int ldrun_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                            const void *src, size_t size) {
    if (size != sizeof(LdrunStateBlob)) {
        return 0;
    }
    const LdrunStateBlob *st = (const LdrunStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_main_rom, sizeof(g_main_rom));
    memcpy(&cpu->mem[0xD000], st->ram_d000, sizeof(st->ram_d000));

    g_hw = st->hw;
    g_hw.dsw1 = ldrun_dsw1_from_cfg(cfg);
    g_hw.dsw2 = ldrun_dsw2_from_cfg(cfg);
    g_hw.sys = 0xFFu;
    g_hw.p1  = 0xFFu;
    g_hw.p2  = 0xFFu;
    g_hw.coin_prev = 0u;
    g_hw.coin_pulse = 0u;
    ldrun_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    ldrun_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void ldrun_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu cmd=%llu | snd_irq=%llu snd_nmi=%llu ay0=%llu ay1=%llu msm1=%llu msm2=%llu peak=%d snd_miss=%llu",
           (unsigned long long)g_hw.main_irqs,
           (unsigned long long)g_hw.snd_cmds,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.snd_nmis,
           (unsigned long long)g_audio.ay0_wr,
           (unsigned long long)g_audio.ay1_wr,
           (unsigned long long)g_audio.msm1_wr,
           (unsigned long long)g_audio.msm2_wr,
           (int)g_audio.peak_sample,
           (unsigned long long)g_audio.snd_missing);
}

static const GameDriver g_ldrun_driver = {
    .id                  = "ldrun",
    .title               = "Lode Runner (set 1, Irem 1984)",
    .default_cfg         = "games/ldrun/ldrun.cfg",
    .default_rom_dir     = "rom/ldrun",
    .default_missing     = "faltantes_ldrun.txt",
    .default_quicksave   = "quicksave_ldrun.bin",
    .default_shot        = "screenshot_ldrun.ppm",
    .fb_w                = LDRUN_FB_W,
    .fb_h                = LDRUN_FB_H,
    .target_hz           = LDRUN_TARGET_HZ,
    .cycles_per_frame    = LDRUN_CYCLES_PER_FRAME,
    .state_magic         = LDRUN_STATE_MAGIC,
    .state_version       = LDRUN_STATE_VERSION,
    .load_roms           = ldrun_load_roms,
    .reset               = ldrun_reset,
    .apply_config        = ldrun_apply_config,
    .set_inputs          = ldrun_set_inputs,
    .on_vblank           = ldrun_on_vblank,
    .audio_open          = ldrun_audio_open,
    .audio_close         = ldrun_audio_close,
    .audio_set_muted     = ldrun_audio_set_muted,
    .audio_is_muted      = ldrun_audio_is_muted,
    .audio_clear_buffers = ldrun_audio_clear_buffers,
    .audio_catchup       = ldrun_audio_catchup,
    .audio_submit        = ldrun_audio_submit,
    .audio_set_speed     = ldrun_audio_set_speed,
    .render_frame        = ldrun_render_frame,
    .get_framebuffer     = ldrun_get_framebuffer,
    .save_ppm            = ldrun_save_ppm,
    .state_size          = ldrun_state_size,
    .save_state          = ldrun_save_state,
    .load_state          = ldrun_load_state,
    .print_test_stats    = ldrun_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "Dig Left",
    .btn2_label          = "Dig Right",
    .has_difficulty      = 1,
    .has_overclock       = 0,
};

const GameDriver *game_get_driver(void) {
    return &g_ldrun_driver;
}

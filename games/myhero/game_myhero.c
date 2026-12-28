#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact My Hero (US, not encrypted, Sega System 1 sys1pio) timing from MAME system1.cpp:
 *   MASTER_CLOCK = 20 MHz, Main Z80 = 4.000 MHz (MASTER/5)
 *   PIXEL_CLOCK  = 10 MHz (MASTER/2), HTOTAL = 640, VTOTAL = 260 -> 60.096154 Hz
 *   66,560 Z80 cycles per frame (260 lines x 256 cycles/line)
 */
#define MYHERO_CYCLES_PER_FRAME 66560u
#define MYHERO_TARGET_HZ        (20000000.0 / (2.0 * 640.0 * 260.0))

#define MYHERO_STATE_MAGIC   0x5453484Du /* "MHST" little-endian */
#define MYHERO_STATE_VERSION 1u

typedef struct {
    uint8_t         ram[0x3000]; /* 0xC000..0xEFFF: work + sprite + palette + video RAM */
    MyheroHW        hw;
    MyheroAudioSave audio;
} MyheroStateBlob;

static uint8_t     g_rom_backup[0xC000]; /* 48 KB unencrypted Z80 ROM */
static MyheroHW    g_hw;
static MyheroVideo g_video;
static MyheroAudio g_audio;
static Z80CPU     *g_last_cpu = NULL;

static uint8_t myhero_swa_from_cfg(const DkongConfig *cfg) {
    /* SWA (coinage, active-LOW, MAME system1_generic): 0xFF = 1C/1C on both coin slots */
    uint8_t c = 0x0Fu;
    if (cfg) {
        switch (cfg->coinage) {
            case 0: c = 0x0Fu; break; /* 1C_1C */
            case 1: c = 0x09u; break; /* 2C_1C */
            case 2: c = 0x08u; break; /* 3C_1C */
            case 3: c = 0x07u; break; /* 4C_1C */
            case 4: c = 0x07u; break; /* 4C_1C (max on System 1) */
            case 5: c = 0x0Eu; break; /* 1C_2C */
            case 6: c = 0x0Du; break; /* 1C_3C */
            case 7: c = 0x0Cu; break; /* 1C_4C */
            default: c = 0x0Fu; break;
        }
    }
    return (uint8_t)(c | (c << 4));
}

static uint8_t myhero_swb_from_cfg(const DkongConfig *cfg) {
    /* SWB (active-LOW DIPs, MAME system1.cpp:1456-1474 myhero):
     *   bit 0:    Cabinet (1=Upright, 0=Cocktail)
     *   bit 1:    Demo Sounds (0x00=On, 0x02=Off)
     *   bits 2-3: Lives (0x0C=3, 0x08=4, 0x04=5, 0x00=Infinite)
     *   bits 4-5: Bonus Life (0x30=30000, 0x20=50000, 0x10=70000, 0x00=90000)
     *   bit 6:    Difficulty (0x40=Easy, 0x00=Hard)
     *   bit 7:    Unused (0x80)
     */
    if (!cfg) {
        return 0xFDu;
    }
    uint8_t v = 0x80u; /* Demo Sounds=On (0x00), Unused (0x80) */
    if (cfg->cabinet) v |= 0x01u; /* 1=Upright, 0=Cocktail */
    switch (cfg->lives) {
        case 3:  v |= 0x0Cu; break; /* 3 lives */
        case 4:  v |= 0x08u; break; /* 4 lives */
        case 5:  v |= 0x04u; break; /* 5 lives */
        case 6:  v |= 0x00u; break; /* Infinite */
        default: v |= 0x0Cu; break;
    }
    if (cfg->bonus <= 7000)       v |= 0x30u; /* 30000 */
    else if (cfg->bonus <= 10000) v |= 0x20u; /* 50000 */
    else if (cfg->bonus <= 15000) v |= 0x10u; /* 70000 */
    else                          v |= 0x00u; /* 90000 */
    if (cfg->difficulty < 2)      v |= 0x40u; /* Easy (0/1), Hard (2/3) */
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

static int myhero_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "epr-6963b.116", &g_rom_backup[0x0000u], 0x4000u)) return 0;
    if (!load_rom_exact(rom_dir, "epr-6964a.109", &g_rom_backup[0x4000u], 0x4000u)) return 0;
    if (!load_rom_exact(rom_dir, "epr-6927.96",   &g_rom_backup[0x8000u], 0x4000u)) return 0;

    if (!myhero_video_load_roms(&g_video, rom_dir)) return 0;
    if (!myhero_audio_load_roms(&g_audio, rom_dir)) return 0;

    /* Bind audio context immediately so win_main.c can open waveOut before reset() */
    myhero_audio_bind(&g_audio);
    return 1;
}

static void myhero_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    z80_reset(cpu);
    cpu->im = 1u;
    cpu->irq_vec = 0x0038u;

    myhero_hw_init(&g_hw);
    g_hw.swa = myhero_swa_from_cfg(cfg);
    g_hw.swb = myhero_swb_from_cfg(cfg);

    myhero_audio_bind(&g_audio);
    myhero_audio_reset(&g_audio);
    g_hw.audio = &g_audio;
    g_hw.video = &g_video;

    myhero_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void myhero_apply_config(const DkongConfig *cfg) {
    g_hw.swa = myhero_swa_from_cfg(cfg);
    g_hw.swb = myhero_swb_from_cfg(cfg);
}

static void myhero_set_inputs(const GameInputs *in) {
    /* MAME system1.cpp:1444-1454 myhero (active-LOW):
     *   P1:     0x02=Btn1 (Attack), 0x04=Btn2 (Jump), 0x10=Down, 0x20=Up, 0x40=Right, 0x80=Left
     *   SYSTEM: 0x01=Coin1, 0x10=Start1, 0x20=Start2
     */
    uint8_t p1 = 0xFFu;
    if (in->jump)    p1 &= (uint8_t)~0x02u; /* Button 1: Attack */
    if (in->button2) p1 &= (uint8_t)~0x04u; /* Button 2: Jump */
    if (in->down)    p1 &= (uint8_t)~0x10u;
    if (in->up)      p1 &= (uint8_t)~0x20u;
    if (in->right)   p1 &= (uint8_t)~0x40u;
    if (in->left)    p1 &= (uint8_t)~0x80u;

    uint8_t sys = 0xFFu;
    if (in->coin)   sys &= (uint8_t)~0x01u;
    if (in->start1) sys &= (uint8_t)~0x10u;
    if (in->start2) sys &= (uint8_t)~0x20u;

    g_hw.p1        = p1;
    g_hw.p2        = 0xFFu;
    g_hw.system_in = sys;
}

static void myhero_run_frame(Z80CPU *cpu, uint64_t target_cycles) {
    myhero_hw_run_frame(cpu, &g_hw, target_cycles);
}

static void myhero_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* VBlank IRQ and collision render occur at scanline 224 inside myhero_hw_run_frame */
}

static void myhero_render_frame(const Z80CPU *cpu) {
    if (g_hw.last_rendered_line < MYHERO_FB_H) {
        myhero_video_render_lines(&g_video, cpu, &g_hw, g_hw.last_rendered_line, MYHERO_FB_H);
        g_hw.last_rendered_line = MYHERO_FB_H;
    }
}

static const uint32_t *myhero_get_framebuffer(void) {
    return g_video.fb;
}

static int myhero_save_ppm(const char *path) {
    return myhero_video_save_ppm(&g_video, path);
}

static size_t myhero_state_size(void) {
    return sizeof(MyheroStateBlob);
}

static int myhero_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(MyheroStateBlob)) {
        return 0;
    }
    MyheroStateBlob *st = (MyheroStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, &g_last_cpu->mem[0xC000u], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    st->hw.video = NULL;
    myhero_audio_save(&g_audio, &st->audio);
    return 1;
}

static int myhero_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                             const void *src, size_t size) {
    if (size != sizeof(MyheroStateBlob)) {
        return 0;
    }
    const MyheroStateBlob *st = (const MyheroStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    memcpy(&cpu->mem[0xC000u], st->ram, sizeof(st->ram));

    g_hw = st->hw;
    g_hw.swa       = myhero_swa_from_cfg(cfg);
    g_hw.swb       = myhero_swb_from_cfg(cfg);
    g_hw.p1        = 0xFFu;
    g_hw.p2        = 0xFFu;
    g_hw.system_in = 0xFFu;

    myhero_audio_bind(&g_audio);
    myhero_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    g_hw.video = &g_video;

    myhero_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void myhero_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("vb=%llu | pio=%llu snd_irq=%llu snd_nmi=%llu sn1=%llu sn2=%llu snd_miss=%llu peak=%d",
           (unsigned long long)g_hw.vblank_irqs,
           (unsigned long long)g_hw.pio_sound_writes,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.snd_nmis,
           (unsigned long long)g_audio.sn1.st.writes,
           (unsigned long long)g_audio.sn2.st.writes,
           (unsigned long long)g_audio.snd_missing,
           (int)g_audio.peak_sample);
}

static const GameDriver g_myhero_driver = {
    .id                  = "myhero",
    .title               = "My Hero (US, not encrypted)",
    .default_cfg         = "games/myhero/myhero.cfg",
    .default_rom_dir     = "rom/myhero",
    .default_missing     = "faltantes_myhero.txt",
    .default_quicksave   = "quicksave_myhero.bin",
    .default_shot        = "screenshot_myhero.ppm",
    .fb_w                = MYHERO_FB_W,
    .fb_h                = MYHERO_FB_H,
    .target_hz           = MYHERO_TARGET_HZ,
    .cycles_per_frame    = MYHERO_CYCLES_PER_FRAME,
    .state_magic         = MYHERO_STATE_MAGIC,
    .state_version       = MYHERO_STATE_VERSION,
    .num_buttons         = 2,
    .btn1_label          = "Attack",
    .btn2_label          = "Jump",
    .has_difficulty      = 1,
    .load_roms           = myhero_load_roms,
    .reset               = myhero_reset,
    .apply_config        = myhero_apply_config,
    .set_inputs          = myhero_set_inputs,
    .run_frame_z80       = myhero_run_frame,
    .on_vblank           = myhero_on_vblank,
    .audio_open          = myhero_audio_open,
    .audio_close         = myhero_audio_close,
    .audio_set_muted     = myhero_audio_set_muted,
    .audio_is_muted      = myhero_audio_is_muted,
    .audio_clear_buffers = myhero_audio_clear_buffers,
    .audio_catchup       = myhero_audio_catchup,
    .audio_submit        = myhero_audio_submit,
    .audio_set_speed     = myhero_audio_set_speed,
    .render_frame        = myhero_render_frame,
    .get_framebuffer     = myhero_get_framebuffer,
    .save_ppm            = myhero_save_ppm,
    .state_size          = myhero_state_size,
    .save_state          = myhero_save_state,
    .load_state          = myhero_load_state,
    .print_test_stats    = myhero_print_test_stats,
};

const GameDriver *game_get_driver(void) {
    return &g_myhero_driver;
}

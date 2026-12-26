#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Wonder Boy (Sega System 1, 315-5177) timing from MAME system1.cpp:
 *   MASTER_CLOCK = 20 MHz, Main Z80 = 4.000 MHz (MASTER/5)
 *   PIXEL_CLOCK  = 10 MHz (MASTER/2), HTOTAL = 640, VTOTAL = 260 -> 60.096154 Hz
 *   66,560 Z80 cycles per frame (260 lines x 256 cycles/line)
 */
#define WBOY_CYCLES_PER_FRAME 66560u
#define WBOY_TARGET_HZ        (20000000.0 / (2.0 * 640.0 * 260.0))

#define WBOY_STATE_MAGIC   0x54534257u /* "WBST" little-endian */
#define WBOY_STATE_VERSION 1u

typedef struct {
    uint8_t       ram[0x3000]; /* 0xC000..0xEFFF: work + sprite + palette + video RAM */
    WboyHW        hw;
    WboyAudioSave audio;
} WboyStateBlob;

static uint8_t    g_rom_backup[0xC000]; /* 48 KB: 0x0000..0x7FFF decrypted DATA, 0x8000..0xBFFF raw */
static WboyHW     g_hw;
static WboyVideo  g_video;
static WboyAudio  g_audio;
static Z80CPU    *g_last_cpu = NULL;

/* Sega 315-5177 decryption tables from MAME src/devices/machine/segacrp2_device.cpp */
static void decrypt_sega_315_5177_data(uint8_t *buf, size_t len) {
    static const uint8_t swaptable[24][4] = {
        { 6,4,2,0 }, { 4,6,2,0 }, { 2,4,6,0 }, { 0,4,2,6 },
        { 6,2,4,0 }, { 6,0,2,4 }, { 6,4,0,2 }, { 2,6,4,0 },
        { 4,2,6,0 }, { 4,6,0,2 }, { 6,0,4,2 }, { 0,6,4,2 },
        { 4,0,6,2 }, { 0,4,6,2 }, { 6,2,0,4 }, { 2,6,0,4 },
        { 0,6,2,4 }, { 2,0,6,4 }, { 0,2,6,4 }, { 4,2,0,6 },
        { 2,4,0,6 }, { 4,0,2,6 }, { 2,0,4,6 }, { 0,2,4,6 },
    };
    static const uint8_t xor_table[128] = {
        0x04,0x54,0x51,0x15,0x40,0x44,0x01,0x51,0x55,0x10,0x44,0x41,
        0x05,0x55,0x50,0x14,0x41,0x45,0x00,0x50,0x54,0x11,0x45,0x40,
        0x04,0x54,0x51,0x15,0x40,0x44,0x01,0x51,0x55,0x10,0x44,0x41,
        0x05,0x55,0x50,0x14,0x41,0x45,0x00,0x50,0x54,0x11,0x45,0x40,
        0x04,0x54,0x51,0x15,0x40,0x44,0x01,0x51,0x55,0x10,0x44,0x41,
        0x05,0x55,0x50,0x14,
        0x04,0x54,0x51,0x15,0x40,0x44,0x01,0x51,0x55,0x10,0x44,0x41,
        0x05,0x55,0x50,0x14,0x41,0x45,0x00,0x50,0x54,0x11,0x45,0x40,
        0x04,0x54,0x51,0x15,0x40,0x44,0x01,0x51,0x55,0x10,0x44,0x41,
        0x05,0x55,0x50,0x14,0x41,0x45,0x00,0x50,0x54,0x11,0x45,0x40,
        0x04,0x54,0x51,0x15,0x40,0x44,0x01,0x51,0x55,0x10,0x44,0x41,
        0x05,0x55,0x50,0x14,
    };
    static const uint8_t swap_table[128] = {
        0,0,0,0,
        1,1,1,1,1,
        2,2,2,2,2,
        3,3,3,3,
        4,4,4,4,4,
        5,5,5,5,5,
        6,6,6,6,6,
        7,7,7,7,7,
        8,8,8,8,
        9,9,9,9,9,
        10,10,10,10,10,
        11,11,11,11,11,
        12,12,12,12,12,
        13,13,
        8,8,8,8,
        9,9,9,9,9,
        10,10,10,10,10,
        11,11,11,11,
        12,12,12,12,12,
        13,13,13,13,13,
        14,14,14,14,14,
        15,15,15,15,15,
        16,16,16,16,
        17,17,17,17,17,
        18,18,18,18,18,
        19,19,19,19,19,
        20,20,20,20,20,
        21,21,
    };

    for (size_t a = 0; a < len; a++) {
        uint8_t src = buf[a];
        int row = (int)((((a >> 14) & 1u) << 5)
                      | (((a >> 12) & 1u) << 4)
                      | (((a >> 9) & 1u) << 3)
                      | (((a >> 6) & 1u) << 2)
                      | (((a >> 3) & 1u) << 1)
                      | (a & 1u));
        const uint8_t *t = swaptable[swap_table[2 * row + 1]];
        uint8_t v = (uint8_t)((src & 0xAAu)
                            | (((src >> t[0]) & 1u) << 6)
                            | (((src >> t[1]) & 1u) << 4)
                            | (((src >> t[2]) & 1u) << 2)
                            | ((src >> t[3]) & 1u));
        buf[a] = (uint8_t)(v ^ xor_table[2 * row + 1]);
    }
}

static uint8_t wboy_swa_from_cfg(const DkongConfig *cfg) {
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

static uint8_t wboy_swb_from_cfg(const DkongConfig *cfg) {
    /* SWB (active-LOW DIPs, MAME system1.cpp wboy):
     *   bit 0:    Cabinet (1=Upright, 0=Cocktail)
     *   bit 1:    Demo Sounds (0=On, 1=Off)
     *   bits 2-3: Lives (0x0C=3, 0x08=4, 0x04=5, 0x00=Free Play)
     *   bit 4:    Bonus Life (0x00=30k/120k/210k/300k, 0x10=30k/100k/170k/240k)
     *   bit 5:    Allow Continue (0x20=Yes, 0x00=No)
     *   bit 6:    Difficulty (0x40=Easy, 0x00=Hard)
     *   bit 7:    Unused (0x80)
     */
    if (!cfg) {
        return 0xEDu;
    }
    uint8_t v = 0xA0u; /* Continue=Yes (0x20), Unused (0x80), Demo Sounds=On (0x00) */
    if (cfg->cabinet) v |= 0x01u; /* 1=Upright, 0=Cocktail */
    switch (cfg->lives) {
        case 3:  v |= 0x0Cu; break; /* 3 lives */
        case 4:  v |= 0x08u; break; /* 4 lives */
        case 5:  v |= 0x04u; break; /* 5 lives */
        case 6:  v |= 0x00u; break; /* Free Play */
        default: v |= 0x0Cu; break;
    }
    if (cfg->bonus >= 15000) v |= 0x10u; /* 30k/100k/170k/240k */
    if (cfg->difficulty < 2) v |= 0x40u; /* Easy (0/1), Hard (2/3) */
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

static int wboy_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "epr-7489.116", &g_rom_backup[0x0000u], 0x4000u)) return 0;
    if (!load_rom_exact(rom_dir, "epr-7490.109", &g_rom_backup[0x4000u], 0x4000u)) return 0;
    if (!load_rom_exact(rom_dir, "epr-7491.96",  &g_rom_backup[0x8000u], 0x4000u)) return 0;

    /* Decrypt DATA bytes for 0x0000..0x7FFF only; 0x8000..0xBFFF is raw unencrypted */
    decrypt_sega_315_5177_data(g_rom_backup, 0x8000u);

    if (!wboy_video_load_roms(&g_video, rom_dir)) return 0;
    if (!wboy_audio_load_roms(&g_audio, rom_dir)) return 0;

    /* Bind audio context immediately so win_main.c can open waveOut before reset() */
    wboy_audio_bind(&g_audio);
    return 1;
}

static void wboy_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    z80_reset(cpu);
    cpu->im = 1u;
    cpu->irq_vec = 0x0038u;

    wboy_hw_init(&g_hw);
    g_hw.swa = wboy_swa_from_cfg(cfg);
    g_hw.swb = wboy_swb_from_cfg(cfg);

    wboy_audio_bind(&g_audio);
    wboy_audio_reset(&g_audio);
    g_hw.audio = &g_audio;
    g_hw.video = &g_video;

    wboy_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void wboy_apply_config(const DkongConfig *cfg) {
    g_hw.swa = wboy_swa_from_cfg(cfg);
    g_hw.swb = wboy_swb_from_cfg(cfg);
}

static void wboy_set_inputs(const GameInputs *in) {
    /* MAME system1.cpp wboy (active-LOW):
     *   P1:     0x02=Btn1 (Fire/Run), 0x04=Btn2 (Jump), 0x40=Right, 0x80=Left
     *   SYSTEM: 0x01=Coin1, 0x10=Start1, 0x20=Start2
     */
    uint8_t p1 = 0xFFu;
    if (in->jump)    p1 &= (uint8_t)~0x02u; /* Button 1: Fire / Run faster */
    if (in->button2) p1 &= (uint8_t)~0x04u; /* Button 2: Jump */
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

static void wboy_run_frame(Z80CPU *cpu, uint64_t target_cycles) {
    wboy_hw_run_frame(cpu, &g_hw, target_cycles);
}

static void wboy_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* VBlank IRQ and collision render occur at scanline 224 inside wboy_hw_run_frame */
}

static void wboy_render_frame(const Z80CPU *cpu) {
    if (g_hw.last_rendered_line < WBOY_FB_H) {
        wboy_video_render_lines(&g_video, cpu, &g_hw, g_hw.last_rendered_line, WBOY_FB_H);
        g_hw.last_rendered_line = WBOY_FB_H;
    }
}

static const uint32_t *wboy_get_framebuffer(void) {
    return g_video.fb;
}

static int wboy_save_ppm(const char *path) {
    return wboy_video_save_ppm(&g_video, path);
}

static size_t wboy_state_size(void) {
    return sizeof(WboyStateBlob);
}

static int wboy_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(WboyStateBlob)) {
        return 0;
    }
    WboyStateBlob *st = (WboyStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, &g_last_cpu->mem[0xC000u], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    st->hw.video = NULL;
    wboy_audio_save(&g_audio, &st->audio);
    return 1;
}

static int wboy_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                           const void *src, size_t size) {
    if (size != sizeof(WboyStateBlob)) {
        return 0;
    }
    const WboyStateBlob *st = (const WboyStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    memcpy(&cpu->mem[0xC000u], st->ram, sizeof(st->ram));

    g_hw = st->hw;
    g_hw.swa       = wboy_swa_from_cfg(cfg);
    g_hw.swb       = wboy_swb_from_cfg(cfg);
    g_hw.p1        = 0xFFu;
    g_hw.p2        = 0xFFu;
    g_hw.system_in = 0xFFu;

    wboy_audio_bind(&g_audio);
    wboy_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    g_hw.video = &g_video;

    wboy_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void wboy_print_test_stats(uint64_t frames, double elapsed) {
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

static const GameDriver g_wboy_driver = {
    .id                  = "wboy",
    .title               = "Wonder Boy (set 1, 315-5177)",
    .default_cfg         = "games/wboy/wboy.cfg",
    .default_rom_dir     = "rom/wboy",
    .default_missing     = "faltantes_wboy.txt",
    .default_quicksave   = "quicksave_wboy.bin",
    .default_shot        = "screenshot_wboy.ppm",
    .fb_w                = WBOY_FB_W,
    .fb_h                = WBOY_FB_H,
    .target_hz           = WBOY_TARGET_HZ,
    .cycles_per_frame    = WBOY_CYCLES_PER_FRAME,
    .state_magic         = WBOY_STATE_MAGIC,
    .state_version       = WBOY_STATE_VERSION,
    .num_buttons         = 2,
    .btn1_label          = "Fire / Run",
    .btn2_label          = "Jump",
    .has_difficulty      = 1,
    .load_roms           = wboy_load_roms,
    .reset               = wboy_reset,
    .apply_config        = wboy_apply_config,
    .set_inputs          = wboy_set_inputs,
    .run_frame_z80       = wboy_run_frame,
    .on_vblank           = wboy_on_vblank,
    .audio_open          = wboy_audio_open,
    .audio_close         = wboy_audio_close,
    .audio_set_muted     = wboy_audio_set_muted,
    .audio_is_muted      = wboy_audio_is_muted,
    .audio_clear_buffers = wboy_audio_clear_buffers,
    .audio_catchup       = wboy_audio_catchup,
    .audio_submit        = wboy_audio_submit,
    .audio_set_speed     = wboy_audio_set_speed,
    .render_frame        = wboy_render_frame,
    .get_framebuffer     = wboy_get_framebuffer,
    .save_ppm            = wboy_save_ppm,
    .state_size          = wboy_state_size,
    .save_state          = wboy_save_state,
    .load_state          = wboy_load_state,
    .print_test_stats    = wboy_print_test_stats,
};

const GameDriver *game_get_driver(void) {
    return &g_wboy_driver;
}

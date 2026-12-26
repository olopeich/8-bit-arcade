#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Xain'd Sleena timing from MAME src/mame/technos/xain.cpp:168-171,512:
 *   XTAL = 12 MHz, PIXEL_CLOCK = 6 MHz, HTOTAL = 384, VTOTAL = 272 -> 57.440476 Hz
 *   MC6809E clock = 12/8 = 1.5 MHz E-clock -> 384 / 4 = 96 E-cycles/scanline
 *   E-cycles per frame = 272 * 96 = 26,112
 */
#define XSLEENA_SCANLINES        272
#define XSLEENA_CYCLES_PER_FRAME (272u * 96u)
#define XSLEENA_TARGET_HZ        (6000000.0 / (384.0 * 272.0))

#define XSLEENA_STATE_MAGIC   0x54534C58u /* "XLST" little-endian */
#define XSLEENA_STATE_VERSION 3u

typedef struct {
    uint8_t          ram_a[0x4000]; /* 0x0000..0x3FFF (shared, char, bg1, bg0, spr, pal) */
    XsleenaHWSave    hw;
    XsleenaMcuSave   mcu;
    XsleenaAudioSave audio;
} XsleenaStateBlob;

static uint8_t      g_rom_a_fixed[0x8000];    /* p9-08.ic66 @ 0x8000..0xFFFF */
static uint8_t      g_rom_a_banks[2][0x4000]; /* pa-09.ic65 banks 0..1 */
static uint8_t      g_rom_b_fixed[0x8000];    /* p1-0.ic29  @ 0x8000..0xFFFF */
static uint8_t      g_rom_b_banks[2][0x4000]; /* p0-0.ic15  banks 0..1 */
static uint8_t      g_rom_mcu[0x0800];        /* pz-0.113   MC68705P5S */

static XsleenaHW    g_hw;
static XsleenaVideo g_video;
static XsleenaAudio g_audio;

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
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

static uint8_t xsleena_dsw0_from_cfg(const DkongConfig *cfg) {
    /* MAME xain.cpp:397-419 (active-LOW):
     *   bits 0..1: Coin B (0x03 = 1C_1C)
     *   bits 2..3: Coin A (0x0C = 1C_1C)
     *   bit 4: Demo Sounds (0x10 = On)
     *   bit 5: Allow Continue (0x20 = Yes)
     *   bit 6: Cabinet (0x00 = Upright, 0x40 = Cocktail)
     *   bit 7: Flip Screen (0x00 = Off)
     */
    uint8_t coin_a = 0x0Cu;
    uint8_t cab    = 0x00u;
    if (cfg) {
        switch (cfg->coinage) {
            case 0: coin_a = 0x0Cu; break; /* 1C_1C */
            case 1: coin_a = 0x00u; break; /* 2C_1C */
            case 5: coin_a = 0x08u; break; /* 1C_2C */
            case 6: coin_a = 0x04u; break; /* 1C_3C */
            default: coin_a = 0x0Cu; break;
        }
        cab = cfg->cabinet ? 0x00u : 0x40u;
    }
    return (uint8_t)(0x33u & ~0x0Cu) | coin_a | cab;
}

static uint8_t xsleena_dsw1_from_cfg(const DkongConfig *cfg) {
    /* MAME xain.cpp:421-441 (active-LOW):
     *   bits 0..1: Difficulty (3=Easy, 2=Normal, 1=Hard, 0=Hardest)
     *   bits 2..3: Game Time (3=Slow, 2=Normal, 1=Fast, 0=Very Fast)
     *   bits 4..5: Bonus Life (3=20k/70k/e70k, 2=30k/80k/e80k, 1=20k/80k, 0=30k/80k)
     *   bits 6..7: Lives (3=3, 2=4, 1=6, 0=Infinite)
     */
    uint8_t diff  = 0x02u; /* Normal */
    uint8_t time  = 0x08u; /* Normal */
    uint8_t bonus = 0x30u; /* 20k 70k every 70k */
    uint8_t lives = 0xC0u; /* 3 */
    if (cfg) {
        switch (cfg->difficulty) {
            case 0: diff = 0x03u; break;
            case 1: diff = 0x02u; break;
            case 2: diff = 0x01u; break;
            case 3: diff = 0x00u; break;
            default: diff = 0x02u; break;
        }
        switch (cfg->lives) {
            case 3: lives = 0xC0u; break;
            case 4: lives = 0x80u; break;
            case 5: lives = 0x40u; break;
            case 6: lives = 0x40u; break;
            default: lives = 0xC0u; break;
        }
        switch (cfg->bonus) {
            case 7000:  bonus = 0x30u; break;
            case 10000: bonus = 0x20u; break;
            case 15000: bonus = 0x10u; break;
            case 20000: bonus = 0x00u; break;
            default:    bonus = 0x30u; break;
        }
    }
    return (uint8_t)(lives | bonus | time | diff);
}

static int xsleena_load_roms(const char *rom_dir) {
    uint8_t pa[0x8000];
    uint8_t p0[0x8000];

    if (!load_exact(rom_dir, "p9-08.ic66", g_rom_a_fixed, sizeof(g_rom_a_fixed)) ||
        !load_exact(rom_dir, "pa-09.ic65", pa, sizeof(pa)) ||
        !load_exact(rom_dir, "p1-0.ic29",  g_rom_b_fixed, sizeof(g_rom_b_fixed)) ||
        !load_exact(rom_dir, "p0-0.ic15",  p0, sizeof(p0)) ||
        !load_exact(rom_dir, "pz-0.113",   g_rom_mcu, sizeof(g_rom_mcu))) {
        return 0;
    }

    memcpy(g_rom_a_banks[0], &pa[0x0000], 0x4000u);
    memcpy(g_rom_a_banks[1], &pa[0x4000], 0x4000u);
    memcpy(g_rom_b_banks[0], &p0[0x0000], 0x4000u);
    memcpy(g_rom_b_banks[1], &p0[0x4000], 0x4000u);

    xsleena_audio_bind(&g_audio);
    if (!xsleena_audio_load_roms(&g_audio, rom_dir)) {
        return 0;
    }
    return xsleena_video_load_roms(&g_video, rom_dir);
}

static void xsleena_apply_config(const DkongConfig *cfg) {
    g_hw.dsw0 = xsleena_dsw0_from_cfg(cfg);
    g_hw.dsw1 = xsleena_dsw1_from_cfg(cfg);
    int oc = (cfg && cfg->overclock >= 1 && cfg->overclock <= 4) ? cfg->overclock : 1;
    g_hw.overclock = (uint8_t)oc;
}

int xsleena_get_overclock(void) {
    return (g_hw.overclock >= 1u && g_hw.overclock <= 4u) ? (int)g_hw.overclock : 1;
}

void xsleena_set_overclock(uint8_t oc) {
    g_hw.overclock = (oc >= 1u && oc <= 4u) ? oc : 1u;
}

void xsleena_reset_dual(M6809CPU *cpu_a, M6809CPU *cpu_b,
                        const DkongConfig *cfg, const char *missing_path) {
    memset(cpu_a, 0, sizeof(*cpu_a));
    memset(cpu_b, 0, sizeof(*cpu_b));

    memcpy(&cpu_a->mem[0x8000], g_rom_a_fixed, sizeof(g_rom_a_fixed));
    memcpy(&cpu_b->mem[0x8000], g_rom_b_fixed, sizeof(g_rom_b_fixed));

    g_hw.video = &g_video;
    g_hw.audio = &g_audio;
    xsleena_hw_reset(&g_hw, cpu_a, cpu_b, g_rom_a_banks, g_rom_b_banks, g_rom_mcu);
    xsleena_audio_bind(&g_audio);
    xsleena_audio_reset(&g_audio);
    xsleena_apply_config(cfg);
    xsleena_video_rebuild_palette(&g_video, &g_hw);

    xsleena_hw_attach_a(cpu_a, &g_hw);
    xsleena_hw_attach_b(cpu_b, &g_hw);

    cpu_a->missing_path = missing_path;
    cpu_b->missing_path = "faltantes_xsleena_sub.txt";

    m6809_reset(cpu_a);
    m6809_reset(cpu_b);
}

static inline int scanline_to_vcount(int scanline) {
    int vcount = scanline + 8;
    if (vcount < 0x100) {
        return vcount;
    }
    return (vcount - 0x18) | 0x100;
}

void xsleena_on_scanline_start(M6809CPU *cpu_a, int scanline) {
    int prev_sl = (scanline == 0) ? (XSLEENA_SCANLINES - 1) : (scanline - 1);
    int vcount_old = scanline_to_vcount(prev_sl);
    int vcount = scanline_to_vcount(scanline);

    if (scanline > 0) {
        xsleena_video_render_scanline(&g_video, cpu_a->mem, &g_hw, scanline - 1);
    }

    /* FIRQ (IMS) fires every 8th scanline (rising edge of bit 3) */
    if (!(vcount_old & 8) && (vcount & 8)) {
        g_hw.state.firq_count++;
        m6809_set_firq(cpu_a, 1);
    }

    /* NMI fires at vcount == 0xF8 (248) and stays latched until write 0x3A09 */
    if (vcount == 0xF8) {
        g_hw.state.nmi_count++;
        m6809_set_nmi(cpu_a, 1);
    }

    /* VBLANK input bit raised 1 scanline early (MAME xain.cpp:220 hack for 0xA26B loop) */
    g_hw.state.vblank = (vcount >= 247) ? 1u : 0u;
}

void xsleena_step_mcu(uint64_t cpu_a_cycles) {
    /* MCU bus clock is 3 MHz / 4 = 750 kHz = half of CPU A 1.5 MHz E-clock */
    taito68705_run(&g_hw.mcu, cpu_a_cycles / 2u);
}

void xsleena_render_full_snapshot(const M6809CPU *cpu_a) {
    xsleena_video_render_full(&g_video, cpu_a->mem, &g_hw);
}

void xsleena_sync_banks_after_load(M6809CPU *cpu_a, M6809CPU *cpu_b) {
    uint8_t ba = cpu_a->rom_bank & 1u;
    uint8_t bb = cpu_b->rom_bank & 1u;
    cpu_a->rom_bank = ba;
    cpu_b->rom_bank = bb;
    memcpy(&cpu_a->mem[0x4000], g_rom_a_banks[ba], 0x4000u);
    memcpy(&cpu_b->mem[0x4000], g_rom_b_banks[bb], 0x4000u);
}

static void xsleena_set_inputs(const GameInputs *in) {
    /* MAME xain.cpp:377-395 (active-LOW) */
    uint8_t p1 = 0xFFu;
    if (in->right)   p1 &= (uint8_t)~0x01u;
    if (in->left)    p1 &= (uint8_t)~0x02u;
    if (in->up)      p1 &= (uint8_t)~0x04u;
    if (in->down)    p1 &= (uint8_t)~0x08u;
    if (in->jump)    p1 &= (uint8_t)~0x10u; /* BUTTON1: Fire */
    if (in->button2) p1 &= (uint8_t)~0x20u; /* BUTTON2: Jump */
    if (in->start1)  p1 &= (uint8_t)~0x40u;
    if (in->start2)  p1 &= (uint8_t)~0x80u;

    uint8_t p2 = 0xFFu;
    if (in->coin)    p2 &= (uint8_t)~0x40u; /* COIN1 */

    g_hw.p1_in = p1;
    g_hw.p2_in = p2;
}

static const uint32_t *xsleena_get_framebuffer(void) {
    return g_video.fb;
}

static int xsleena_save_ppm(const char *path) {
    return xsleena_video_save_ppm(&g_video, path);
}

static size_t xsleena_state_size(void) {
    return sizeof(XsleenaStateBlob);
}

static int xsleena_save_state(void *dst, size_t cap) {
    if (cap < sizeof(XsleenaStateBlob) || !g_hw.cpu_a) {
        return 0;
    }
    XsleenaStateBlob *b = (XsleenaStateBlob *)dst;
    memcpy(b->ram_a, g_hw.cpu_a->mem, sizeof(b->ram_a));
    b->hw = g_hw.state;
    xsleena_hw_save_mcu(&g_hw.mcu, &b->mcu);
    xsleena_audio_save(&g_audio, &b->audio);
    return 1;
}

static int xsleena_load_state_m6809(M6809CPU *cpu_a, const DkongConfig *cfg,
                                    const char *missing_path,
                                    const void *src, size_t size) {
    (void)cfg;
    (void)missing_path;
    if (size != sizeof(XsleenaStateBlob)) {
        return 0;
    }
    const XsleenaStateBlob *b = (const XsleenaStateBlob *)src;
    memcpy(cpu_a->mem, b->ram_a, sizeof(b->ram_a));
    g_hw.state = b->hw;
    xsleena_hw_load_mcu(&g_hw.mcu, &b->mcu);
    xsleena_audio_load(&g_audio, &b->audio);
    xsleena_video_rebuild_palette(&g_video, &g_hw);
    return 1;
}

static void xsleena_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("nmi=%u firq=%u irqA=%u irqB=%u mcu=%u snd=%u snd_irq=%llu snd_firq=%llu ym0_wr=%llu ym1_wr=%llu keyon=%llu peak=%d snd_miss=%llu pri=%u oc=%u",
           (unsigned)g_hw.state.nmi_count,
           (unsigned)g_hw.state.firq_count,
           (unsigned)g_hw.state.irq_a_count,
           (unsigned)g_hw.state.irq_b_count,
           (unsigned)g_hw.state.mcu_cmd_count,
           (unsigned)g_hw.state.sound_cmd_count,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.snd_firqs,
           (unsigned long long)g_audio.ym[0].reg_writes,
           (unsigned long long)g_audio.ym[1].reg_writes,
           (unsigned long long)(g_audio.ym[0].key_ons + g_audio.ym[1].key_ons),
           (int)g_audio.peak_sample,
           (unsigned long long)g_audio.snd_missing,
           (unsigned)g_hw.state.pri,
           (unsigned)xsleena_get_overclock());
}

static const GameDriver g_xsleena_driver = {
    .id                = "xsleena",
    .title             = "Xain'd Sleena (World)",
    .default_cfg       = "games/xsleena/xsleena.cfg",
    .default_rom_dir   = "rom/xsleena",
    .default_missing   = "faltantes_xsleena.txt",
    .default_quicksave = "quicksave_xsleena.bin",
    .default_shot      = "screenshot_xsleena.ppm",

    .fb_w              = XSLEENA_FB_W,
    .fb_h              = XSLEENA_FB_H,
    .target_hz         = XSLEENA_TARGET_HZ,
    .cycles_per_frame  = XSLEENA_CYCLES_PER_FRAME,
    .state_magic       = XSLEENA_STATE_MAGIC,
    .state_version     = XSLEENA_STATE_VERSION,

    .load_roms           = xsleena_load_roms,
    .reset               = NULL,
    .apply_config        = xsleena_apply_config,
    .set_inputs          = xsleena_set_inputs,
    .on_vblank           = NULL,

    .audio_open          = xsleena_audio_open,
    .audio_close         = xsleena_audio_close,
    .audio_set_muted     = xsleena_audio_set_muted,
    .audio_is_muted      = xsleena_audio_is_muted,
    .audio_clear_buffers = xsleena_audio_clear_buffers,
    .audio_catchup       = xsleena_audio_catchup,
    .audio_submit        = xsleena_audio_submit,
    .audio_set_speed     = xsleena_audio_set_speed,

    .render_frame        = NULL,
    .get_framebuffer     = xsleena_get_framebuffer,
    .save_ppm            = xsleena_save_ppm,

    .state_size          = xsleena_state_size,
    .save_state          = xsleena_save_state,
    .load_state          = NULL,

    .print_test_stats    = xsleena_print_test_stats,

    .num_buttons         = 2,
    .btn1_label          = "Fire",
    .btn2_label          = "Jump",
    .has_difficulty      = 1,
    .has_overclock       = 1,

    .reset_m6809         = NULL,
    .on_vblank_m6809     = NULL,
    .render_frame_m6809  = NULL,
    .load_state_m6809    = xsleena_load_state_m6809,
};

const GameDriver *game_get_driver(void) {
    return &g_xsleena_driver;
}

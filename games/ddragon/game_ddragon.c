#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

#define DDRAGON_STATE_MAGIC   0x54534444u /* "DDST" little-endian */
#define DDRAGON_STATE_VERSION 2u

typedef struct {
    uint8_t           ram[0x3800]; /* 0x0000..0x37FF (work RAM, palette, FG, comram mirror, sprites, BG) */
    DdragonHWSave     hw;
    DdragonSubCpuSave sub;
    DdragonAudioSave  audio;
} DdragonStateBlob;

static uint8_t      g_rom_fixed[0x8000];     /* 21j-1.26 (0x8000..0xFFFF) */
static uint8_t      g_rom_banks[6][0x4000];  /* 21j-2-3.25, 21a-3.24, 21j-4.23 (6 x 16 KB @ 0x4000..0x7FFF) */
static uint8_t      g_sub_rom[0x4000];       /* 21jm-0.ic55 (HD63701Y0 @ 0xC000..0xFFFF) */
static DdragonHW    g_hw;
static DdragonVideo g_video;
static DdragonAudio g_audio;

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

static uint8_t ddragon_dsw0_from_cfg(const DkongConfig *cfg) {
    /* MAME ddragon.cpp:624-649 (active-LOW):
     *   bits 0..2: Coin A (0x07=1C/1C, 0x02=2C/1C, 0x01=3C/1C, 0x00=4C/1C, 0x06=1C/2C, 0x05=1C/3C, 0x04=1C/4C, 0x03=1C/5C)
     *   bits 3..5: Coin B (same shifted by 3; default 0x38=1C/1C)
     *   bit 6: Cabinet (0x40=Upright, 0x00=Cocktail)
     *   bit 7: Flip Screen (0x80=Off)
     */
    uint8_t coin = 0x07u;
    uint8_t cab  = 0x40u;
    if (cfg) {
        switch (cfg->coinage) {
            case 0: coin = 0x07u; break; /* 1C/1C */
            case 1: coin = 0x02u; break; /* 2C/1C */
            case 2: coin = 0x01u; break; /* 3C/1C */
            case 3: coin = 0x00u; break; /* 4C/1C */
            case 4: coin = 0x03u; break; /* 1C/5C fallback */
            case 5: coin = 0x06u; break; /* 1C/2C */
            case 6: coin = 0x05u; break; /* 1C/3C */
            case 7: coin = 0x04u; break; /* 1C/4C */
            default: coin = 0x07u; break;
        }
        cab = cfg->cabinet ? 0x40u : 0x00u;
    }
    return (uint8_t)(0x80u | cab | (coin << 3) | coin);
}

static uint8_t ddragon_dsw1_from_cfg(const DkongConfig *cfg) {
    /* MAME ddragon.cpp:650-670 (active-LOW):
     *   bits 0..1: Difficulty (0x01=Easy, 0x03=Medium, 0x02=Hard, 0x00=Hardest)
     *   bit 2: Demo Sounds (0x04=On)
     *   bit 3: Unused (0x08)
     *   bits 4..5: Bonus (0x30=30k and every 60k)
     *   bits 6..7: Lives (0xC0=2, 0x80=3, 0x40=4, 0x00=Infinite)
     */
    uint8_t diff  = 0x03u; /* Medium */
    uint8_t bonus = 0x30u; /* 30k / 60k */
    uint8_t lives = 0x80u; /* 3 lives */
    if (cfg) {
        switch (cfg->difficulty) {
            case 0: diff = 0x01u; break; /* Easy */
            case 1: diff = 0x03u; break; /* Medium */
            case 2: diff = 0x02u; break; /* Hard */
            case 3: diff = 0x00u; break; /* Hardest */
            default: diff = 0x03u; break;
        }
        switch (cfg->lives) {
            case 2: lives = 0xC0u; break;
            case 3: lives = 0x80u; break;
            case 4: lives = 0x40u; break;
            case 5:
            case 6: lives = 0x40u; break; /* cap at 4 (0x00 is Infinite cheat) */
            default: lives = 0x80u; break;
        }
        switch (cfg->bonus) {
            case 7000:  bonus = 0x10u; break; /* 20k */
            case 10000: bonus = 0x30u; break; /* 30k and every 60k */
            case 15000: bonus = 0x00u; break; /* 40k */
            case 20000: bonus = 0x20u; break; /* 40k and every 80k */
            default:    bonus = 0x30u; break;
        }
    }
    return (uint8_t)(lives | bonus | 0x08u | 0x04u | diff);
}

static int ddragon_load_roms(const char *rom_dir) {
    if (!load_exact(rom_dir, "21j-1.26",   g_rom_fixed,    sizeof(g_rom_fixed))) return 0;
    if (!load_exact(rom_dir, "21j-2-3.25", g_rom_banks[0], 0x8000u)) return 0;
    if (!load_exact(rom_dir, "21a-3.24",   g_rom_banks[2], 0x8000u)) return 0;
    if (!load_exact(rom_dir, "21j-4.23",   g_rom_banks[4], 0x8000u)) return 0;
    if (!load_exact(rom_dir, "21jm-0.ic55", g_sub_rom,     sizeof(g_sub_rom))) return 0;
    if (!ddragon_video_load_roms(&g_video, rom_dir)) return 0;
    if (!ddragon_audio_load_roms(&g_audio, rom_dir)) return 0;
    ddragon_audio_bind(&g_audio);
    return 1;
}

static void ddragon_apply_config(const DkongConfig *cfg) {
    g_hw.dsw0 = ddragon_dsw0_from_cfg(cfg);
    g_hw.dsw1 = ddragon_dsw1_from_cfg(cfg);
    ddragon_hw_set_overclock(&g_hw, cfg ? cfg->overclock : 1);
}

static void ddragon_reset_m6809(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    memset(cpu, 0, sizeof(*cpu));
    memcpy(&cpu->mem[0x4000], g_rom_banks[0], 0x4000u);
    memcpy(&cpu->mem[0x8000], g_rom_fixed,    sizeof(g_rom_fixed));
    cpu->rom_bank     = 0u;
    cpu->missing_path = missing_path;

    ddragon_audio_reset(&g_audio);
    ddragon_audio_bind(&g_audio);
    ddragon_hw_init(&g_hw, cpu, g_rom_banks, g_sub_rom, &g_video, &g_audio);
    ddragon_hw_reset(&g_hw, cpu);
    ddragon_apply_config(cfg);

    memset(g_video.palette, 0, sizeof(g_video.palette));
    memset(g_video.fb, 0, sizeof(g_video.fb));
    g_video.frame_rendered = 0;

    m6809_reset(cpu);
}

static void ddragon_set_inputs(const GameInputs *in) {
    /* MAME ddragon.cpp:603-678 (active-LOW) */
    uint8_t p1 = 0xFFu;
    if (in->right)   p1 &= (uint8_t)~0x01u;
    if (in->left)    p1 &= (uint8_t)~0x02u;
    if (in->up)      p1 &= (uint8_t)~0x04u;
    if (in->down)    p1 &= (uint8_t)~0x08u;
    if (in->jump)    p1 &= (uint8_t)~0x10u; /* BUTTON1: Punch */
    if (in->button2) p1 &= (uint8_t)~0x20u; /* BUTTON2: Jump */
    if (in->start1)  p1 &= (uint8_t)~0x40u;
    if (in->start2)  p1 &= (uint8_t)~0x80u;

    uint8_t p2 = 0xFFu;
    if (in->coin)    p2 &= (uint8_t)~0x40u; /* COIN1 */

    uint8_t extra = 0x07u;
    if (in->button3) extra &= (uint8_t)~0x02u; /* BUTTON3: Kick (P1) */

    g_hw.p1_in    = p1;
    g_hw.p2_in    = p2;
    g_hw.extra_in = extra;
}

static void ddragon_run_frame_m6809(M6809CPU *cpu, uint64_t target_cycles) {
    ddragon_hw_step_frame(&g_hw, cpu, target_cycles);
}

static void ddragon_on_vblank_m6809(M6809CPU *cpu) {
    (void)cpu; /* NMI & FIRQ are generated line-by-line inside ddragon_hw_step_frame */
}

static void ddragon_render_frame_m6809(const M6809CPU *cpu) {
    if (!g_video.frame_rendered) {
        ddragon_video_render_full(&g_video, cpu->mem, &g_hw);
    }
    g_video.frame_rendered = 0;
}

static const uint32_t *ddragon_get_framebuffer(void) {
    return g_video.fb;
}

static int ddragon_save_ppm(const char *path) {
    return ddragon_video_save_ppm(&g_video, path);
}

static size_t ddragon_state_size(void) {
    return sizeof(DdragonStateBlob);
}

static int ddragon_save_state(void *dst, size_t cap) {
    if (cap < sizeof(DdragonStateBlob) || !g_hw.main_cpu) {
        return 0;
    }
    DdragonStateBlob *b = (DdragonStateBlob *)dst;
    memcpy(b->ram, g_hw.main_cpu->mem, sizeof(b->ram));
    g_hw.state.rom_bank = g_hw.main_cpu->rom_bank;
    b->hw = g_hw.state;
    ddragon_hw_save_sub(&g_hw, &b->sub);
    ddragon_audio_save(&g_audio, &b->audio);
    return 1;
}

static int ddragon_load_state_m6809(M6809CPU *cpu, const DkongConfig *cfg,
                                    const char *missing_path,
                                    const void *src, size_t size) {
    if (size != sizeof(DdragonStateBlob)) {
        return 0;
    }
    const DdragonStateBlob *b = (const DdragonStateBlob *)src;
    memset(cpu, 0, sizeof(*cpu));
    memcpy(cpu->mem, b->ram, sizeof(b->ram));
    memcpy(&cpu->mem[0x8000], g_rom_fixed, sizeof(g_rom_fixed));
    cpu->missing_path = missing_path;

    g_hw.state = b->hw;
    ddragon_hw_load_sub(&g_hw, &b->sub);
    ddragon_hw_attach(&g_hw, cpu);
    ddragon_hw_sync_banks_after_load(&g_hw, cpu);
    ddragon_audio_load(&g_audio, &b->audio);
    ddragon_audio_bind(&g_audio);
    ddragon_video_rebuild_palette(&g_video, cpu->mem);
    ddragon_apply_config(cfg);
    g_video.frame_rendered = 0;
    return 1;
}

static void ddragon_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("nmi=%u firq=%u irq=%u sub_nmi=%u sub_miss=%u snd_cmd=%u snd_irq=%llu snd_firq=%llu ym_wr=%llu keyon=%llu adpcm=%llu peak=%d snd_miss=%llu oc=%u",
           (unsigned)g_hw.state.nmi_count,
           (unsigned)g_hw.state.firq_count,
           (unsigned)g_hw.state.main_irq_count,
           (unsigned)g_hw.state.sub_nmi_count,
           (unsigned)g_hw.state.sub_miss_count,
           (unsigned)g_hw.state.sound_cmd_count,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.snd_firqs,
           (unsigned long long)g_audio.ym.reg_writes,
           (unsigned long long)g_audio.ym.key_ons,
           (unsigned long long)g_audio.adpcm_starts,
           (int)g_audio.peak_sample,
           (unsigned long long)g_audio.snd_missing,
           (unsigned)g_hw.overclock);
}

static const GameDriver g_ddragon_driver = {
    .id                  = "ddragon",
    .title               = "Double Dragon (World set 1)",
    .default_cfg         = "games/ddragon/ddragon.cfg",
    .default_rom_dir     = "rom/ddragon",
    .default_missing     = "faltantes_ddragon.txt",
    .default_quicksave   = "quicksave_ddragon.bin",
    .default_shot        = "screenshot_ddragon.ppm",
    .fb_w                = DDRAGON_FB_W,
    .fb_h                = DDRAGON_FB_H,
    .target_hz           = DDRAGON_TARGET_HZ,
    .cycles_per_frame    = DDRAGON_CYCLES_PER_FRAME,
    .state_magic         = DDRAGON_STATE_MAGIC,
    .state_version       = DDRAGON_STATE_VERSION,
    .load_roms           = ddragon_load_roms,
    .reset               = NULL,
    .apply_config        = ddragon_apply_config,
    .set_inputs          = ddragon_set_inputs,
    .on_vblank           = NULL,
    .audio_open          = ddragon_audio_open,
    .audio_close         = ddragon_audio_close,
    .audio_set_muted     = ddragon_audio_set_muted,
    .audio_is_muted      = ddragon_audio_is_muted,
    .audio_clear_buffers = ddragon_audio_clear_buffers,
    .audio_catchup       = ddragon_audio_catchup,
    .audio_submit        = ddragon_audio_submit,
    .audio_set_speed     = ddragon_audio_set_speed,
    .render_frame        = NULL,
    .get_framebuffer     = ddragon_get_framebuffer,
    .save_ppm            = ddragon_save_ppm,
    .state_size          = ddragon_state_size,
    .save_state          = ddragon_save_state,
    .load_state          = NULL,
    .print_test_stats    = ddragon_print_test_stats,
    .num_buttons         = 3,
    .btn1_label          = "Punch",
    .btn2_label          = "Jump",
    .btn3_label          = "Kick",
    .has_difficulty      = 1,
    .has_overclock       = 1,
    .reset_m6809         = ddragon_reset_m6809,
    .on_vblank_m6809     = ddragon_on_vblank_m6809,
    .render_frame_m6809  = ddragon_render_frame_m6809,
    .load_state_m6809    = ddragon_load_state_m6809,
    .run_frame_z80       = NULL,
    .run_frame_m6809     = ddragon_run_frame_m6809,
};

const GameDriver *game_get_driver(void) {
    return &g_ddragon_driver;
}

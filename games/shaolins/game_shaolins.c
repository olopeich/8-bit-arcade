#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Shao-lin's Road (Konami GX477) timing from MAME shaolins.cpp:
 *   OSC     = 18.432 MHz
 *   MC6809E = OSC / 12 = 1.536 MHz
 *   PIXEL   = OSC / 3  = 6.144 MHz, HTOTAL=384, VTOTAL=264 -> 60.6060606 Hz
 *   25,344 MC6809 cycles/frame
 */
#define SHAOLINS_TARGET_HZ     (6144000.0 / (384.0 * 264.0))
#define SHAOLINS_STATE_MAGIC   0x4C4F4853u /* "SHOL" little-endian */
#define SHAOLINS_STATE_VERSION 1u

typedef struct {
    uint8_t           ram[0x1800]; /* 0x2800..0x3FFF (spriteram1/2, colorram, videoram) */
    ShaolinsHWState   hw;
    ShaolinsAudioSave audio;
} ShaolinsStateBlob;

static uint8_t       g_rom[0xA000]; /* 0x6000..0xFFFF (40 KB) */
static ShaolinsHW    g_hw;
static ShaolinsVideo g_video;
static ShaolinsAudio g_audio;
static M6809CPU     *g_last_cpu = NULL;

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

static uint8_t sh_dsw1_from_cfg(const DkongConfig *cfg) {
    /* MAME shaolins.cpp:362-398 (active-LOW, Coin A in bits 0..3, Coin B in bits 4..7) */
    uint8_t coin = 0x0Fu; /* 1C_1C */
    if (cfg) {
        switch (cfg->coinage) {
            case 0: coin = 0x0Fu; break; /* 1C_1C */
            case 1: coin = 0x08u; break; /* 2C_1C */
            case 2: coin = 0x05u; break; /* 3C_1C */
            case 3: coin = 0x02u; break; /* 4C_1C */
            case 4: coin = 0x0Eu; break; /* 1C_2C */
            case 5: coin = 0x0Du; break; /* 1C_3C */
            case 6: coin = 0x0Cu; break; /* 1C_4C */
            case 7: coin = 0x00u; break; /* Free Play */
            default: coin = 0x0Fu; break;
        }
    }
    return (uint8_t)(0xF0u | coin);
}

static uint8_t sh_dsw2_from_cfg(const DkongConfig *cfg) {
    /* MAME shaolins.cpp:400-421 (active-LOW):
     *   bits 0-1: Lives (3=2, 2=3, 1=5, 0=7)
     *   bit 2:    Cabinet (0=Upright, 4=Cocktail)
     *   bits 3-4: Bonus (0x18=30k/70k, 0x10=40k/80k, 0x08=40k, 0x00=50k)
     *   bits 5-6: Difficulty (0x60=Easy, 0x40=Medium, 0x20=Hard, 0x00=Hardest)
     *   bit 7:    Demo Sounds (0x00=On, 0x80=Off)
     */
    uint8_t lives = 0x02u; /* 3 lives */
    uint8_t cab   = 0x00u; /* Upright */
    uint8_t bonus = 0x18u; /* 30k / 70k */
    uint8_t diff  = 0x40u; /* Medium */

    if (cfg) {
        switch (cfg->lives) {
            case 2:  lives = 0x03u; break;
            case 3:  lives = 0x02u; break;
            case 4:
            case 5:  lives = 0x01u; break;
            case 6:
            case 7:  lives = 0x00u; break;
            default: lives = 0x02u; break;
        }
        cab = cfg->cabinet ? 0x00u : 0x04u;
        if (cfg->bonus <= 30000)      bonus = 0x18u;
        else if (cfg->bonus <= 40000) bonus = 0x10u;
        else                          bonus = 0x00u;
        switch (cfg->difficulty) {
            case 0:  diff = 0x60u; break; /* Easy */
            case 1:  diff = 0x40u; break; /* Medium */
            case 2:  diff = 0x20u; break; /* Hard */
            case 3:  diff = 0x00u; break; /* Hardest */
            default: diff = 0x40u; break;
        }
    }
    return (uint8_t)(diff | bonus | cab | lives); /* Demo Sounds ON (bit 7 = 0) */
}

static int sh_load_roms(const char *rom_dir) {
    if (!load_exact(rom_dir, "kikrd8.bin",  &g_rom[0x0000], 0x2000) ||
        !load_exact(rom_dir, "kikrd9.bin",  &g_rom[0x2000], 0x4000) ||
        !load_exact(rom_dir, "kikrd11.bin", &g_rom[0x6000], 0x4000)) {
        return 0;
    }
    if (!shaolins_video_load_roms(&g_video, rom_dir)) {
        return 0;
    }
    shaolins_audio_bind(&g_audio);
    return 1;
}

static void sh_apply_config(const DkongConfig *cfg) {
    g_hw.dsw1 = sh_dsw1_from_cfg(cfg);
    g_hw.dsw2 = sh_dsw2_from_cfg(cfg);
    g_hw.dsw3 = 0x0Fu; /* Flip OFF, Upright Single, Service OFF */
}

static void sh_reset_m6809(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu, 0, sizeof(*cpu));
    /* 0x4000..0x5FFF zero-filled (unpopulated extra ROM check) */
    memcpy(&cpu->mem[0x6000], g_rom, sizeof(g_rom));

    shaolins_hw_reset(&g_hw);
    shaolins_audio_bind(&g_audio);
    shaolins_audio_reset(&g_audio);
    g_hw.audio = &g_audio;
    sh_apply_config(cfg);
    shaolins_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    m6809_reset(cpu);
}

static void sh_set_inputs(const GameInputs *in) {
    /* MAME shaolins.cpp:340-360 (active-LOW) */
    uint8_t sys = 0xFFu;
    uint8_t p1  = 0xFFu;

    if (in) {
        if (in->coin && !g_hw.coin_prev) {
            g_hw.coin_pulse = 3u;
        }
        g_hw.coin_prev = in->coin ? 1u : 0u;
        if (g_hw.coin_pulse > 0u) {
            sys &= (uint8_t)~0x01u;
            g_hw.coin_pulse--;
        }
        if (in->start1) sys &= (uint8_t)~0x08u;
        if (in->start2) sys &= (uint8_t)~0x10u;

        if (in->left)    p1 &= (uint8_t)~0x01u;
        if (in->right)   p1 &= (uint8_t)~0x02u;
        if (in->up)      p1 &= (uint8_t)~0x04u;
        if (in->down)    p1 &= (uint8_t)~0x08u;
        if (in->jump)    p1 &= (uint8_t)~0x10u; /* Button 1: Kick */
        if (in->button2) p1 &= (uint8_t)~0x20u; /* Button 2: Jump */
    }

    g_hw.system_in = sys;
    g_hw.p1_in     = p1;
    g_hw.p2_in     = 0xFFu;
}

static void sh_run_frame_m6809(M6809CPU *cpu, uint64_t target_cycles) {
    shaolins_hw_step_frame(cpu, &g_hw, target_cycles);
}

static void sh_on_vblank_m6809(M6809CPU *cpu) {
    (void)cpu; /* IRQ & 16V NMI driven by shaolins_hw_step_frame */
}

static void sh_render_frame_m6809(const M6809CPU *cpu) {
    shaolins_video_render(&g_video, cpu->mem, &g_hw);
}

static const uint32_t *sh_get_framebuffer(void) {
    return g_video.fb;
}

static int sh_save_ppm(const char *path) {
    return shaolins_video_save_ppm(&g_video, path);
}

static size_t sh_state_size(void) {
    return sizeof(ShaolinsStateBlob);
}

static int sh_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(ShaolinsStateBlob)) {
        return 0;
    }
    ShaolinsStateBlob *st = (ShaolinsStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, &g_last_cpu->mem[0x2800], sizeof(st->ram));
    st->hw = g_hw.state;
    shaolins_audio_save(&g_audio, &st->audio);
    return 1;
}

static int sh_load_state_m6809(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(ShaolinsStateBlob)) {
        return 0;
    }
    const ShaolinsStateBlob *st = (const ShaolinsStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x2800], st->ram, sizeof(st->ram));
    memcpy(&cpu->mem[0x6000], g_rom, sizeof(g_rom));

    g_hw.state = st->hw;
    sh_apply_config(cfg);
    g_hw.system_in  = 0xFFu;
    g_hw.p1_in      = 0xFFu;
    g_hw.p2_in      = 0xFFu;
    g_hw.coin_prev  = 0u;
    g_hw.coin_pulse = 0u;
    shaolins_audio_bind(&g_audio);
    shaolins_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    shaolins_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void sh_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
#ifdef _WIN32
    int aopen = g_audio.waveout_open;
#else
    int aopen = 0;
#endif
    printf("irq=%llu nmi=%llu pal=%u scr=%u | sn1_wr=%llu sn2_wr=%llu peak=%d audio_open=%d",
           (unsigned long long)g_hw.state.irq_count,
           (unsigned long long)g_hw.state.nmi_count,
           (unsigned)g_hw.state.palettebank,
           (unsigned)g_hw.state.scroll,
           (unsigned long long)g_audio.sn1.st.writes,
           (unsigned long long)g_audio.sn2.st.writes,
           (int)g_audio.peak_sample,
           aopen);
}

static const GameDriver g_shaolins_driver = {
    .id                  = "shaolins",
    .title               = "Shao-lin's Road (Konami)",
    .default_cfg         = "games/shaolins/shaolins.cfg",
    .default_rom_dir     = "rom/shaolins",
    .default_missing     = "faltantes_shaolins.txt",
    .default_quicksave   = "quicksave_shaolins.bin",
    .default_shot        = "screenshot_shaolins.ppm",
    .fb_w                = SHAOLINS_FB_W,
    .fb_h                = SHAOLINS_FB_H,
    .target_hz           = SHAOLINS_TARGET_HZ,
    .cycles_per_frame    = SHAOLINS_CYCLES_PER_FRAME,
    .state_magic         = SHAOLINS_STATE_MAGIC,
    .state_version       = SHAOLINS_STATE_VERSION,
    .load_roms           = sh_load_roms,
    .apply_config        = sh_apply_config,
    .set_inputs          = sh_set_inputs,
    .audio_open          = shaolins_audio_open,
    .audio_close         = shaolins_audio_close,
    .audio_set_muted     = shaolins_audio_set_muted,
    .audio_is_muted      = shaolins_audio_is_muted,
    .audio_clear_buffers = shaolins_audio_clear_buffers,
    .audio_catchup       = shaolins_audio_catchup,
    .audio_submit        = shaolins_audio_submit,
    .audio_set_speed     = shaolins_audio_set_speed,
    .get_framebuffer     = sh_get_framebuffer,
    .save_ppm            = sh_save_ppm,
    .state_size          = sh_state_size,
    .save_state          = sh_save_state,
    .print_test_stats    = sh_print_test_stats,
    .reset_m6809         = sh_reset_m6809,
    .on_vblank_m6809     = sh_on_vblank_m6809,
    .render_frame_m6809  = sh_render_frame_m6809,
    .load_state_m6809    = sh_load_state_m6809,
    .run_frame_m6809     = sh_run_frame_m6809,
    .num_buttons         = 2,
    .btn1_label          = "Kick",
    .btn2_label          = "Jump",
    .has_difficulty      = 1,
    .has_overclock       = 0,
};

const GameDriver *game_get_driver(void) {
    return &g_shaolins_driver;
}

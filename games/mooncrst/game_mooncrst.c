#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Moon Cresta (Nichibutsu 1980) timing from MAME galaxian.cpp:
 *   XTAL = 18.432 MHz, Z80 = XTAL/6 = 3.072 MHz
 *   PIXEL = XTAL/3 = 6.144 MHz, HTOTAL = 384, VTOTAL = 264 -> 60.6060606 Hz
 *   50,688 Z80 cycles/frame
 */
#define MOONCRST_CYCLES_PER_FRAME 50688u
#define MOONCRST_TARGET_HZ        (18432000.0 / (3.0 * 384.0 * 264.0))

#define MOONCRST_STATE_MAGIC   0x5453524Du /* "MRST" little-endian */
#define MOONCRST_STATE_VERSION 2u

typedef struct {
    uint8_t           work_ram[0x0400]; /* 0x8000..0x83FF */
    uint8_t           videoram[0x0400]; /* 0x9000..0x93FF */
    uint8_t           objram[0x0100];   /* 0x9800..0x98FF */
    uint32_t          star_origin;
    MooncrstHW        hw;
    MooncrstAudioSave audio;
} MooncrstStateBlob;

static uint8_t       g_rom_backup[0x4000]; /* 16 KB decrypted Z80 ROM */
static MooncrstHW    g_hw;
static MooncrstVideo g_video;
static MooncrstAudio g_audio;
static Z80CPU       *g_last_cpu = NULL;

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

static void mooncrst_apply_config(const DkongConfig *cfg) {
    /* MAME galaxian.cpp INPUT_PORTS_START(mooncrst) (ALL active-HIGH):
     *   IN0 bit 5:     Cabinet (0x00=Upright, 0x20=Cocktail)
     *   IN1 bit 6:     Bonus   (0x00=30000, 0x40=50000)
     *   IN1 bit 7:     Language (0x80=English, 0x00=Japanese)
     *   IN2 bits 0..1: Coin A (0x00=1C/1C, 0x01=2C/1C, 0x02=3C/1C, 0x03=4C/1C)
     *   IN2 bits 2..3: Coin B (0x00=1C/1C, 0x04=1C/2C, 0x08=1C/3C, 0x0C=Free Play)
     */
    g_hw.dsw_in0 = (cfg && !cfg->cabinet) ? 0x20u : 0x00u;

    uint8_t bonus = (cfg && cfg->bonus >= 40000) ? 0x40u : 0x00u;
    g_hw.dsw_in1 = (uint8_t)(bonus | 0x80u); /* English default */

    uint8_t coin_a = 0x00u;
    uint8_t coin_b = 0x00u;
    if (cfg) {
        switch (cfg->coinage) {
            case 1:  coin_a = 0x01u; break; /* 2C/1C */
            case 2:  coin_a = 0x02u; break; /* 3C/1C */
            case 3:  coin_a = 0x03u; break; /* 4C/1C */
            case 4:  coin_b = 0x04u; break; /* 1C/2C */
            case 5:  coin_b = 0x08u; break; /* 1C/3C */
            case 6:  coin_b = 0x0Cu; break; /* Free Play */
            default: break;                 /* 1C/1C */
        }
    }
    g_hw.dsw_in2 = (uint8_t)(coin_a | coin_b);
}

static int mooncrst_load_roms(const char *rom_dir) {
    static const struct { const char *name; uint32_t off; } k_roms[8] = {
        { "mc1",    0x0000u },
        { "mc2",    0x0800u },
        { "mc3",    0x1000u },
        { "mc4",    0x1800u },
        { "mc5.7r", 0x2000u },
        { "mc6.8d", 0x2800u },
        { "mc7.8e", 0x3000u },
        { "mc8",    0x3800u },
    };
    for (int i = 0; i < 8; i++) {
        if (!load_rom_exact(rom_dir, k_roms[i].name, &g_rom_backup[k_roms[i].off], 0x0800u)) {
            return 0;
        }
    }
    mooncrst_decrypt_rom(g_rom_backup, sizeof(g_rom_backup));
    if (!mooncrst_video_load_roms(&g_video, rom_dir)) {
        return 0;
    }
    mooncrst_audio_bind(&g_audio);
    return 1;
}

static void mooncrst_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    z80_reset(cpu);

    mooncrst_hw_init(&g_hw);
    mooncrst_apply_config(cfg);
    mooncrst_video_reset(&g_video);
    mooncrst_audio_bind(&g_audio);
    mooncrst_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    mooncrst_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void mooncrst_set_inputs(const GameInputs *in) {
    /* ALL inputs are ACTIVE-HIGH (mooncrst) */
    uint8_t in0 = g_hw.dsw_in0;
    uint8_t in1 = g_hw.dsw_in1;
    uint8_t in2 = g_hw.dsw_in2;

    if (in) {
        if (in->coin && !g_hw.coin_prev) {
            g_hw.coin_pulse = 3u;
        }
        g_hw.coin_prev = in->coin ? 1u : 0u;
        if (g_hw.coin_pulse > 0u) {
            in0 |= 0x01u;
            g_hw.coin_pulse--;
        }
        if (in->left)  in0 |= 0x04u;
        if (in->right) in0 |= 0x08u;
        if (in->jump)  in0 |= 0x10u; /* Fire */

        if (in->start1) in1 |= 0x01u;
        if (in->start2) in1 |= 0x02u;
    }

    g_hw.in0 = in0;
    g_hw.in1 = in1;
    g_hw.in2 = in2;
}

static void mooncrst_on_vblank(Z80CPU *cpu) {
    mooncrst_video_advance_stars(&g_video, g_hw.flip_x);
    if (g_hw.nmi_enable) {
        cpu->nmi_pending = 1u;
        g_hw.nmi_count++;
    }
}

static void mooncrst_render_frame(const Z80CPU *cpu) {
    mooncrst_video_render(&g_video, cpu->mem, g_hw.gfxbank,
                          g_hw.stars_enable, g_hw.flip_x, g_hw.flip_y);
}

static const uint32_t *mooncrst_get_framebuffer(void) {
    return mooncrst_video_framebuffer(&g_video);
}

static int mooncrst_save_ppm(const char *path) {
    return mooncrst_video_save_ppm(&g_video, path);
}

static size_t mooncrst_state_size(void) {
    return sizeof(MooncrstStateBlob);
}

static int mooncrst_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(MooncrstStateBlob)) {
        return 0;
    }
    MooncrstStateBlob *st = (MooncrstStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->work_ram, &g_last_cpu->mem[0x8000], sizeof(st->work_ram));
    memcpy(st->videoram, &g_last_cpu->mem[0x9000], sizeof(st->videoram));
    memcpy(st->objram,   &g_last_cpu->mem[0x9800], sizeof(st->objram));
    st->star_origin = g_video.star_origin;
    st->hw = g_hw;
    st->hw.audio = NULL;
    mooncrst_audio_save(&g_audio, &st->audio);
    return 1;
}

static int mooncrst_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(MooncrstStateBlob)) {
        return 0;
    }
    const MooncrstStateBlob *st = (const MooncrstStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    memcpy(&cpu->mem[0x8000], st->work_ram, sizeof(st->work_ram));
    memcpy(&cpu->mem[0x9000], st->videoram, sizeof(st->videoram));
    memcpy(&cpu->mem[0x9800], st->objram,   sizeof(st->objram));
    g_video.star_origin = st->star_origin;
    g_hw = st->hw;
    g_hw.coin_prev  = 0u;
    g_hw.coin_pulse = 0u;
    mooncrst_apply_config(cfg);
    mooncrst_audio_bind(&g_audio);
    mooncrst_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    mooncrst_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void mooncrst_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
#ifdef _WIN32
    int aopen = g_audio.waveout_open;
#else
    int aopen = 0;
#endif
    printf("nmi=%llu stars=%u bank=%u%u%u | snd_wr=%llu peak=%d audio_open=%d",
           (unsigned long long)g_hw.nmi_count,
           (unsigned)g_hw.stars_enable,
           (unsigned)g_hw.gfxbank[0],
           (unsigned)g_hw.gfxbank[1],
           (unsigned)g_hw.gfxbank[2],
           (unsigned long long)g_audio.reg_writes,
           (int)g_audio.peak_sample,
           aopen);
}

static const GameDriver g_mooncrst_driver = {
    .id                  = "mooncrst",
    .title               = "Moon Cresta (Nichibutsu)",
    .default_cfg         = "games/mooncrst/mooncrst.cfg",
    .default_rom_dir     = "rom/mooncrst",
    .default_missing     = "faltantes_mooncrst.txt",
    .default_quicksave   = "quicksave_mooncrst.bin",
    .default_shot        = "screenshot_mooncrst.ppm",
    .fb_w                = MOONCRST_FB_W,
    .fb_h                = MOONCRST_FB_H,
    .target_hz           = MOONCRST_TARGET_HZ,
    .cycles_per_frame    = MOONCRST_CYCLES_PER_FRAME,
    .state_magic         = MOONCRST_STATE_MAGIC,
    .state_version       = MOONCRST_STATE_VERSION,
    .load_roms           = mooncrst_load_roms,
    .reset               = mooncrst_reset,
    .apply_config        = mooncrst_apply_config,
    .set_inputs          = mooncrst_set_inputs,
    .on_vblank           = mooncrst_on_vblank,
    .audio_open          = mooncrst_audio_open,
    .audio_close         = mooncrst_audio_close,
    .audio_set_muted     = mooncrst_audio_set_muted,
    .audio_is_muted      = mooncrst_audio_is_muted,
    .audio_clear_buffers = mooncrst_audio_clear_buffers,
    .audio_catchup       = mooncrst_audio_catchup,
    .audio_submit        = mooncrst_audio_submit,
    .audio_set_speed     = mooncrst_audio_set_speed,
    .render_frame        = mooncrst_render_frame,
    .get_framebuffer     = mooncrst_get_framebuffer,
    .save_ppm            = mooncrst_save_ppm,
    .state_size          = mooncrst_state_size,
    .save_state          = mooncrst_save_state,
    .load_state          = mooncrst_load_state,
    .print_test_stats    = mooncrst_print_test_stats,
    .num_buttons         = 1,
    .btn1_label          = "Fire",
    .has_difficulty      = 0,
};

const GameDriver *game_get_driver(void) {
    return &g_mooncrst_driver;
}

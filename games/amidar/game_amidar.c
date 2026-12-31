#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Konami (turtles / amidar1) timing from MAME galaxian.cpp:
 *   Main Z80 = 18,432,000 / 6 = 3,072,000 Hz
 *   Screen   = 18,432,000 / 3 / (384 * 264) = 60.606061 Hz -> 50,688 cyc/frame
 */
#define AMIDAR_CPU_HZ           (18432000.0 / 6.0)
#define AMIDAR_TARGET_HZ        ((18432000.0 / 3.0) / (384.0 * 264.0))
#define AMIDAR_CYCLES_PER_FRAME 50688u
#define AMIDAR_STATE_MAGIC      0x44494D41u /* "AMID" little-endian */
#define AMIDAR_STATE_VERSION    1u

typedef struct {
    uint8_t         ram_8000[0x0800];
    uint8_t         vram_9000[0x0400];
    uint8_t         objram_9800[0x0100];
    AmidarHW        hw;
    AmidarAudioSave audio;
} AmidarStateBlob;

static uint8_t     g_main_rom[0x4000];
static AmidarHW    g_hw;
static AmidarVideo g_video;
static AmidarAudio g_audio;
static Z80CPU     *g_last_cpu = NULL;

static void amidar_apply_dips(const DkongConfig *cfg) {
    /* INPUT_PORTS_START( amidar ) (MAME galaxian.cpp:5461-5520):
     *   IN1 bits 0-1: Lives (0x03=3, 0x02=4, 0x01=5, 0x00=255)
     *   IN2 bit 1: Demo Sounds (0=On, 1=Off)
     *   IN2 bit 2: Bonus Life (0=30k/50k, 1=50k/50k)
     *   IN2 bit 3: Cabinet (0=Upright, 1=Cocktail)
     *   IN3 bits 0-3/4-7: Coin A/B (0xFF = 1C/1C)
     */
    uint8_t lives = 0x03u;
    uint8_t in2_dips = 0x00u;
    uint8_t coin_a = 0x0Fu;

    if (cfg) {
        switch (cfg->lives) {
            case 3:  lives = 0x03u; break;
            case 4:  lives = 0x02u; break;
            case 5:
            case 6:  lives = 0x01u; break;
            default: lives = 0x03u; break;
        }
        if (cfg->bonus >= 2) in2_dips |= 0x04u; /* 50000 50000 */
        if (cfg->cabinet == 0) in2_dips |= 0x08u; /* Cocktail */

        switch (cfg->coinage) {
            case 0:  coin_a = 0x0Fu; break; /* 1C/1C */
            case 1:  coin_a = 0x01u; break; /* 2C/1C */
            case 2:  coin_a = 0x0Au; break; /* 3C/1C */
            case 3:  coin_a = 0x04u; break; /* 4C/1C */
            case 4:  coin_a = 0x07u; break; /* 1C/2C */
            case 5:  coin_a = 0x0Bu; break; /* 1C/3C */
            case 6:  coin_a = 0x03u; break; /* 1C/4C */
            case 7:  coin_a = 0x00u; break; /* Free Play */
            default: coin_a = 0x0Fu; break;
        }
    }

    g_hw.dsw_lives = lives;
    g_hw.dsw_in2   = in2_dips;
    g_hw.dsw_in3   = (uint8_t)(0xF0u | coin_a);
    g_hw.in1       = (uint8_t)((g_hw.in1 & 0xFCu) | lives);
    g_hw.in2       = (uint8_t)(0xF1u | in2_dips);
    g_hw.in3       = g_hw.dsw_in3;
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

static int amidar_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "amidar.2c", g_main_rom + 0x0000, 0x1000)) return 0;
    if (!load_rom_exact(rom_dir, "amidar.2e", g_main_rom + 0x1000, 0x1000)) return 0;
    if (!load_rom_exact(rom_dir, "amidar.2f", g_main_rom + 0x2000, 0x1000)) return 0;
    if (!load_rom_exact(rom_dir, "amidar.2h", g_main_rom + 0x3000, 0x1000)) return 0;
    if (!amidar_video_load_roms(&g_video, rom_dir)) return 0;
    if (!amidar_audio_load_roms(&g_audio, rom_dir)) return 0;
    amidar_audio_bind(&g_audio);
    return 1;
}

static void amidar_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_main_rom, sizeof(g_main_rom));
    z80_reset(cpu);

    amidar_hw_init(&g_hw);
    amidar_apply_dips(cfg);
    amidar_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    amidar_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void amidar_set_inputs(const GameInputs *in) {
    /* Active-low inputs matching MAME turtles/amidar (galaxian.cpp:5398-5440) */
    uint8_t in0 = 0xFFu;
    uint8_t in1 = (uint8_t)(0xFCu | (g_hw.dsw_lives & 0x03u));
    uint8_t in2 = (uint8_t)(0xF1u | (g_hw.dsw_in2 & 0x0Eu));

    if (in) {
        if (in->jump)   in0 &= (uint8_t)~0x08u; /* Jump */
        if (in->right)  in0 &= (uint8_t)~0x10u;
        if (in->left)   in0 &= (uint8_t)~0x20u;

        if (in->coin && !g_hw.coin_prev) {
            g_hw.coin_pulse = 3u;
        }
        g_hw.coin_prev = in->coin ? 1u : 0u;
        if (g_hw.coin_pulse > 0u) {
            in0 &= (uint8_t)~0x80u; /* Coin 1 */
            g_hw.coin_pulse--;
        }

        if (in->start2) in1 &= (uint8_t)~0x40u;
        if (in->start1) in1 &= (uint8_t)~0x80u;

        if (in->up)     in2 &= (uint8_t)~0x10u;
        if (in->down)   in2 &= (uint8_t)~0x40u;
    }

    g_hw.in0 = in0;
    g_hw.in1 = in1;
    g_hw.in2 = in2;
    g_hw.in3 = g_hw.dsw_in3;
}

static void amidar_on_vblank(Z80CPU *cpu) {
    if (g_hw.irq_enable) {
        cpu->nmi_pending = 1u;
        g_hw.main_nmis++;
    }
}

static void amidar_render_frame(const Z80CPU *cpu) {
    amidar_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *amidar_get_framebuffer(void) {
    return g_video.fb;
}

static int amidar_save_ppm(const char *path) {
    return amidar_video_save_ppm(&g_video, path);
}

static size_t amidar_state_size(void) {
    return sizeof(AmidarStateBlob);
}

static int amidar_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(AmidarStateBlob)) return 0;
    AmidarStateBlob *st = (AmidarStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram_8000,    &g_last_cpu->mem[0x8000], sizeof(st->ram_8000));
    memcpy(st->vram_9000,   &g_last_cpu->mem[0x9000], sizeof(st->vram_9000));
    memcpy(st->objram_9800, &g_last_cpu->mem[0x9800], sizeof(st->objram_9800));
    st->hw = g_hw;
    st->hw.audio = NULL;
    amidar_audio_save(&g_audio, &st->audio);
    return 1;
}

static int amidar_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                             const void *src, size_t size) {
    if (size != sizeof(AmidarStateBlob)) return 0;
    const AmidarStateBlob *st = (const AmidarStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_main_rom, sizeof(g_main_rom));
    memcpy(&cpu->mem[0x8000], st->ram_8000,    sizeof(st->ram_8000));
    memcpy(&cpu->mem[0x9000], st->vram_9000,   sizeof(st->vram_9000));
    memcpy(&cpu->mem[0x9800], st->objram_9800, sizeof(st->objram_9800));

    g_hw = st->hw;
    amidar_apply_dips(cfg);
    g_hw.in0 = 0xFFu;
    g_hw.coin_prev = 0u;
    g_hw.coin_pulse = 0u;
    amidar_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    amidar_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void amidar_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("nmi=%llu cmd=%llu | snd_irq=%llu lrd=%llu ay_wr=%llu peak=%d snd_miss=%llu",
           (unsigned long long)g_hw.main_nmis,
           (unsigned long long)g_hw.snd_cmds,
           (unsigned long long)g_audio.irq_triggers,
           (unsigned long long)g_audio.latch_reads,
           (unsigned long long)g_audio.ay_writes,
           (int)g_audio.peak_sample,
           (unsigned long long)g_audio.snd_missing);
}

static const GameDriver g_amidar_driver = {
    .id                  = "amidar",
    .title               = "Amidar (older, Konami 1981)",
    .default_cfg         = "games/amidar/amidar.cfg",
    .default_rom_dir     = "rom/amidar",
    .default_missing     = "faltantes_amidar.txt",
    .default_quicksave   = "quicksave_amidar.bin",
    .default_shot        = "screenshot_amidar.ppm",
    .fb_w                = AMIDAR_FB_W,
    .fb_h                = AMIDAR_FB_H,
    .target_hz           = AMIDAR_TARGET_HZ,
    .cycles_per_frame    = AMIDAR_CYCLES_PER_FRAME,
    .state_magic         = AMIDAR_STATE_MAGIC,
    .state_version       = AMIDAR_STATE_VERSION,
    .load_roms           = amidar_load_roms,
    .reset               = amidar_reset,
    .apply_config        = amidar_apply_dips,
    .set_inputs          = amidar_set_inputs,
    .on_vblank           = amidar_on_vblank,
    .audio_open          = amidar_audio_open,
    .audio_close         = amidar_audio_close,
    .audio_set_muted     = amidar_audio_set_muted,
    .audio_is_muted      = amidar_audio_is_muted,
    .audio_clear_buffers = amidar_audio_clear_buffers,
    .audio_catchup       = amidar_audio_catchup,
    .audio_submit        = amidar_audio_submit,
    .audio_set_speed     = amidar_audio_set_speed,
    .render_frame        = amidar_render_frame,
    .get_framebuffer     = amidar_get_framebuffer,
    .save_ppm            = amidar_save_ppm,
    .state_size          = amidar_state_size,
    .save_state          = amidar_save_state,
    .load_state          = amidar_load_state,
    .print_test_stats    = amidar_print_test_stats,
    .num_buttons         = 1,
    .btn1_label          = "Jump",
    .has_difficulty      = 0,
    .has_overclock       = 0,
};

const GameDriver *game_get_driver(void) {
    return &g_amidar_driver;
}

#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Contra (GX633) timing from MAME src/mame/konami/contra.cpp:
 *   XTAL          = 24.000 MHz
 *   Main HD6309E  = XTAL / 8 = 3.000 MHz
 *   Pixel clock   = XTAL / 4 = 6.000 MHz, HTOTAL=384, VTOTAL=264 -> 59.185606 Hz
 *   Cycles/frame  = (384 * 264) / 2 = 50,688
 */
#define CONTRA_CYCLES_PER_FRAME 50688u
#define CONTRA_TARGET_HZ        (24000000.0 / (4.0 * 384.0 * 264.0))

#define CONTRA_STATE_MAGIC   0x54534E43u /* "CNST" little-endian */
#define CONTRA_STATE_VERSION 1u

typedef struct {
    uint8_t         pal_ram[0x0100];  /* 0x0C00..0x0CFF */
    uint8_t         main_ram[0x5000]; /* 0x1000..0x5FFF */
    ContraHWState   hw;
    ContraAudioSave audio;
} ContraStateBlob;

static uint8_t     g_main_rom[0x20000]; /* 128 KB (633i02.17a + 633m03.18a) */
static ContraHW    g_hw;
static ContraVideo g_video;
static ContraAudio g_audio;
static M6809CPU   *g_last_cpu = NULL;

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

static uint8_t contra_dsw1_from_cfg(const DkongConfig *cfg) {
    uint8_t coin = 0x0Fu; /* 1C_1C */
    if (cfg) {
        switch (cfg->coinage) {
            case 0: coin = 0x0Fu; break; /* 1C_1C */
            case 1: coin = 0x08u; break; /* 2C_1C */
            case 2: coin = 0x05u; break; /* 3C_1C */
            case 3: coin = 0x02u; break; /* 4C_1C */
            case 4: coin = 0x02u; break; /* 4C_1C */
            case 5: coin = 0x0Eu; break; /* 1C_2C */
            case 6: coin = 0x0Du; break; /* 1C_3C */
            case 7: coin = 0x0Cu; break; /* 1C_4C */
            default: coin = 0x0Fu; break;
        }
    }
    return (uint8_t)(0xF0u | coin);
}

static uint8_t contra_dsw2_from_cfg(const DkongConfig *cfg) {
    /* MAME contra.cpp:649-670 (active-LOW):
     *   0x03 Lives (3=2, 2=3, 1=5, 0=7)
     *   0x04 Unused (0)
     *   0x18 Bonus (18=30K/70K, 10=40K/80K, 08=40K, 00=50K)
     *   0x60 Difficulty (60=Easy, 40=Normal, 20=Hard, 00=Hardest)
     *   0x80 Demo Sounds (0=On, 80=Off)
     */
    uint8_t lives = 0x02u;
    uint8_t bonus = 0x18u;
    uint8_t diff  = 0x40u;

    if (cfg) {
        switch (cfg->lives) {
            case 3: lives = 0x02u; break;
            case 4: lives = 0x02u; break;
            case 5: lives = 0x01u; break;
            case 6: lives = 0x00u; break;
            default: lives = 0x02u; break;
        }
        switch (cfg->bonus) {
            case 7000:  bonus = 0x18u; break;
            case 10000: bonus = 0x10u; break;
            case 15000: bonus = 0x08u; break;
            case 20000: bonus = 0x00u; break;
            default:    bonus = 0x18u; break;
        }
        switch (cfg->difficulty) {
            case 0: diff = 0x60u; break;
            case 1: diff = 0x40u; break;
            case 2: diff = 0x20u; break;
            case 3: diff = 0x00u; break;
            default: diff = 0x40u; break;
        }
    }
    return (uint8_t)(diff | bonus | lives); /* Demo Sounds ON (bit 7 = 0) */
}

static int contra_load_roms(const char *rom_dir) {
    if (!load_exact(rom_dir, "633i02.17a", &g_main_rom[0x00000], 0x10000u) ||
        !load_exact(rom_dir, "633m03.18a", &g_main_rom[0x10000], 0x10000u)) {
        return 0;
    }
    contra_audio_bind(&g_audio);
    if (!contra_audio_load_roms(&g_audio, rom_dir)) {
        return 0;
    }
    return contra_video_load_roms(&g_video, rom_dir);
}

static void contra_apply_config(const DkongConfig *cfg) {
    g_hw.dsw1 = contra_dsw1_from_cfg(cfg);
    g_hw.dsw2 = contra_dsw2_from_cfg(cfg);
    g_hw.dsw3 = 0xFFu; /* Flip OFF, Unused OFF, Service OFF, Stereo ON */
}

static void contra_reset_m6809(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu, 0, sizeof(*cpu));
    memcpy(&cpu->mem[0x8000], &g_main_rom[0x18000], 0x8000u);

    contra_hw_reset(&g_hw);
    g_hw.main_rom = g_main_rom;
    contra_hw_set_bank(cpu, &g_hw, 0u);

    contra_audio_bind(&g_audio);
    contra_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    contra_apply_config(cfg);
    contra_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    m6809_reset(cpu);
}

static void contra_set_inputs(const GameInputs *in) {
    /* MAME contra.cpp + konamipt.h (active-LOW) */
    uint8_t sys = 0xFFu;
    if (in->coin)   sys &= (uint8_t)~0x01u;
    if (in->start1) sys &= (uint8_t)~0x08u;
    if (in->start2) sys &= (uint8_t)~0x10u;

    uint8_t p1 = 0xFFu;
    if (in->left)    p1 &= (uint8_t)~0x01u;
    if (in->right)   p1 &= (uint8_t)~0x02u;
    if (in->up)      p1 &= (uint8_t)~0x04u;
    if (in->down)    p1 &= (uint8_t)~0x08u;
    if (in->jump)    p1 &= (uint8_t)~0x10u; /* Button 1: Shoot */
    if (in->button2) p1 &= (uint8_t)~0x20u; /* Button 2: Jump */

    g_hw.system_in = sys;
    g_hw.p1_in     = p1;
    g_hw.p2_in     = 0xFFu;
}

static void contra_run_frame_m6809(M6809CPU *cpu, uint64_t target_cycles) {
    contra_hw_run_frame(cpu, &g_hw, target_cycles);
}

static void contra_on_vblank_m6809(M6809CPU *cpu) {
    (void)cpu; /* IRQ & sprite buffering handled at scanline 240 in contra_hw_run_frame */
}

static void contra_render_frame_m6809(const M6809CPU *cpu) {
    contra_video_render(&g_video, cpu->mem, &g_hw);
}

static const uint32_t *contra_get_framebuffer(void) {
    return g_video.fb;
}

static int contra_save_ppm(const char *path) {
    return contra_video_save_ppm(&g_video, path);
}

static size_t contra_state_size(void) {
    return sizeof(ContraStateBlob);
}

static int contra_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(ContraStateBlob)) {
        return 0;
    }
    ContraStateBlob *st = (ContraStateBlob *)dst;
    memcpy(st->pal_ram,  &g_last_cpu->mem[0x0C00], sizeof(st->pal_ram));
    memcpy(st->main_ram, &g_last_cpu->mem[0x1000], sizeof(st->main_ram));
    st->hw = g_hw.state;
    contra_audio_save(&g_audio, &st->audio);
    return 1;
}

static int contra_load_state_m6809(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                                   const void *src, size_t size) {
    if (size != sizeof(ContraStateBlob)) {
        return 0;
    }
    const ContraStateBlob *st = (const ContraStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0C00], st->pal_ram,  sizeof(st->pal_ram));
    memcpy(&cpu->mem[0x1000], st->main_ram, sizeof(st->main_ram));
    memcpy(&cpu->mem[0x8000], &g_main_rom[0x18000], 0x8000u);

    g_hw.state = st->hw;
    g_hw.main_rom = g_main_rom;
    contra_hw_set_bank(cpu, &g_hw, st->hw.rom_bank);

    contra_apply_config(cfg);
    g_hw.system_in = 0xFFu;
    g_hw.p1_in     = 0xFFu;
    g_hw.p2_in     = 0xFFu;
    contra_audio_bind(&g_audio);
    contra_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    contra_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void contra_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu snd_irq=%llu ym_wr=%llu ym_ko=%llu snd_miss=%llu peak=%d",
           (unsigned long long)g_hw.state.irq_count,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.ym.reg_writes,
           (unsigned long long)g_audio.ym.key_ons,
           (unsigned long long)g_audio.snd_missing,
           (int)g_audio.peak_sample);
}

static const GameDriver g_contra_driver = {
    .id                  = "contra",
    .title               = "Contra (US / Asia, set 1)",
    .default_cfg         = "games/contra/contra.cfg",
    .default_rom_dir     = "rom/contra",
    .default_missing     = "faltantes_contra.txt",
    .default_quicksave   = "quicksave_contra.bin",
    .default_shot        = "screenshot_contra.ppm",
    .fb_w                = CONTRA_FB_W,
    .fb_h                = CONTRA_FB_H,
    .target_hz           = CONTRA_TARGET_HZ,
    .cycles_per_frame    = CONTRA_CYCLES_PER_FRAME,
    .state_magic         = CONTRA_STATE_MAGIC,
    .state_version       = CONTRA_STATE_VERSION,
    .load_roms           = contra_load_roms,
    .apply_config        = contra_apply_config,
    .set_inputs          = contra_set_inputs,
    .audio_open          = contra_audio_open,
    .audio_close         = contra_audio_close,
    .audio_set_muted     = contra_audio_set_muted,
    .audio_is_muted      = contra_audio_is_muted,
    .audio_clear_buffers = contra_audio_clear_buffers,
    .audio_catchup       = contra_audio_catchup,
    .audio_submit        = contra_audio_submit,
    .audio_set_speed     = contra_audio_set_speed,
    .get_framebuffer     = contra_get_framebuffer,
    .save_ppm            = contra_save_ppm,
    .state_size          = contra_state_size,
    .save_state          = contra_save_state,
    .print_test_stats    = contra_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "Shoot",
    .btn2_label          = "Jump",
    .has_difficulty      = 1,
    .reset_m6809         = contra_reset_m6809,
    .run_frame_m6809     = contra_run_frame_m6809,
    .on_vblank_m6809     = contra_on_vblank_m6809,
    .render_frame_m6809  = contra_render_frame_m6809,
    .load_state_m6809    = contra_load_state_m6809,
};

const GameDriver *game_get_driver(void) {
    return &g_contra_driver;
}

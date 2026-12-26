#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "m6809_gen.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Mikie timing from MAME src/mame/konami/mikie.cpp:449-473:
 *   OSC          = 18.432 MHz
 *   MC6809E      = OSC / 12 = 1.536 MHz
 *   Refresh      = 60.59 Hz -> 25,351 cycles/frame
 */
#define MIKIE_TARGET_HZ        60.59
#define MIKIE_CYCLES_PER_FRAME 25351u

#define MIKIE_STATE_MAGIC   0x54534B4Du /* "MKST" little-endian */
#define MIKIE_STATE_VERSION 1u

typedef struct {
    uint8_t        zp_ram[0x0100];   /* 0x0000..0x00FF */
    uint8_t        main_ram[0x1800]; /* 0x2800..0x3FFF */
    MikieHWState   hw;
    MikieAudioSave audio;
} MikieStateBlob;

static uint8_t    g_rom[0xA000]; /* 0x6000..0xFFFF (40 KB) */
static MikieHW    g_hw;
static MikieVideo g_video;
static MikieAudio g_audio;
static M6809CPU  *g_last_cpu = NULL;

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

static uint8_t mk_dsw1_from_cfg(const DkongConfig *cfg) {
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

static uint8_t mk_dsw2_from_cfg(const DkongConfig *cfg) {
    /* MAME mikie.cpp:361-383 (active-LOW):
     *   0x03 Lives (3=3, 2=4, 1=5, 0=7)
     *   0x04 Cabinet (0=Upright, 4=Cocktail)
     *   0x18 Bonus (18=20k/70k/50k+, 10=30k/90k/60k+, 08=30k only, 00=40k only)
     *   0x60 Difficulty (60=Easy, 40=Medium, 20=Hard, 00=Hardest)
     *   0x80 Demo Sounds (0=On, 80=Off)
     */
    uint8_t lives = 0x03u;
    uint8_t cab   = 0x00u;
    uint8_t bonus = 0x18u;
    uint8_t diff  = 0x60u;

    if (cfg) {
        switch (cfg->lives) {
            case 3: lives = 0x03u; break;
            case 4: lives = 0x02u; break;
            case 5: lives = 0x01u; break;
            case 6: lives = 0x00u; break;
            default: lives = 0x03u; break;
        }
        cab = cfg->cabinet ? 0x00u : 0x04u;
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
            default: diff = 0x60u; break;
        }
    }
    return (uint8_t)(diff | bonus | cab | lives); /* Demo Sounds ON (bit 7 = 0) */
}

static int mk_load_roms(const char *rom_dir) {
    if (!load_exact(rom_dir, "11c_n14.bin", &g_rom[0x0000], 0x2000) ||
        !load_exact(rom_dir, "12a_o13.bin", &g_rom[0x2000], 0x4000) ||
        !load_exact(rom_dir, "12d_o17.bin", &g_rom[0x6000], 0x4000)) {
        return 0;
    }
    mikie_audio_bind(&g_audio);
    if (!mikie_audio_load_roms(&g_audio, rom_dir)) {
        return 0;
    }
    return mikie_video_load_roms(&g_video, rom_dir);
}

static void mk_apply_config(const DkongConfig *cfg) {
    g_hw.dsw1 = mk_dsw1_from_cfg(cfg);
    g_hw.dsw2 = mk_dsw2_from_cfg(cfg);
    g_hw.dsw3 = 0xFEu; /* Flip OFF, Upright Single */
}

static void mk_reset_m6809(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu, 0, sizeof(*cpu));
    memcpy(&cpu->mem[0x6000], g_rom, sizeof(g_rom));

    mikie_hw_reset(&g_hw);
    mikie_audio_bind(&g_audio);
    mikie_audio_reset(&g_audio);
    g_hw.audio = &g_audio;
    mk_apply_config(cfg);
    mikie_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    m6809_reset(cpu);
}

static void mk_set_inputs(const GameInputs *in) {
    /* MAME mikie.cpp:347-356 (active-LOW, Konami 4-way, 2 buttons) */
    uint8_t sys = 0xFFu;
    if (in->coin)   sys &= (uint8_t)~0x01u;
    if (in->start1) sys &= (uint8_t)~0x08u;
    if (in->start2) sys &= (uint8_t)~0x10u;

    uint8_t p1 = 0xFFu;
    if (in->left)    p1 &= (uint8_t)~0x01u;
    if (in->right)   p1 &= (uint8_t)~0x02u;
    if (in->up)      p1 &= (uint8_t)~0x04u;
    if (in->down)    p1 &= (uint8_t)~0x08u;
    if (in->jump)    p1 &= (uint8_t)~0x10u; /* Button 1: Headbutt */
    if (in->button2) p1 &= (uint8_t)~0x20u; /* Button 2: Shout */

    g_hw.system_in = sys;
    g_hw.p1_in     = p1;
    g_hw.p2_in     = 0xFFu;
}

static void mk_run_frame_m6809(M6809CPU *cpu, uint64_t target_cycles) {
    if (cpu->cycles < target_cycles) {
        game_m6809_run(cpu, target_cycles);
    }
}

static void mk_on_vblank_m6809(M6809CPU *cpu) {
    mikie_hw_on_vblank(cpu, &g_hw);
}

static void mk_render_frame_m6809(const M6809CPU *cpu) {
    mikie_video_render(&g_video, cpu->mem, &g_hw);
}

static const uint32_t *mk_get_framebuffer(void) {
    return g_video.fb;
}

static int mk_save_ppm(const char *path) {
    return mikie_video_save_ppm(&g_video, path);
}

static size_t mk_state_size(void) {
    return sizeof(MikieStateBlob);
}

static int mk_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(MikieStateBlob)) {
        return 0;
    }
    MikieStateBlob *st = (MikieStateBlob *)dst;
    memcpy(st->zp_ram,   &g_last_cpu->mem[0x0000], sizeof(st->zp_ram));
    memcpy(st->main_ram, &g_last_cpu->mem[0x2800], sizeof(st->main_ram));
    st->hw = g_hw.state;
    mikie_audio_save(&g_audio, &st->audio);
    return 1;
}

static int mk_load_state_m6809(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(MikieStateBlob)) {
        return 0;
    }
    const MikieStateBlob *st = (const MikieStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0000], st->zp_ram,   sizeof(st->zp_ram));
    memcpy(&cpu->mem[0x2800], st->main_ram, sizeof(st->main_ram));
    memcpy(&cpu->mem[0x6000], g_rom,        sizeof(g_rom));

    g_hw.state = st->hw;
    mk_apply_config(cfg);
    g_hw.system_in = 0xFFu;
    g_hw.p1_in     = 0xFFu;
    g_hw.p2_in     = 0xFFu;
    mikie_audio_bind(&g_audio);
    mikie_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    mikie_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void mk_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu snd_irq=%llu sn1_wr=%llu sn2_wr=%llu snd_miss=%llu peak=%d",
           (unsigned long long)g_hw.state.irq_count,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.sn1.st.writes,
           (unsigned long long)g_audio.sn2.st.writes,
           (unsigned long long)g_audio.snd_missing,
           (int)g_audio.peak_sample);
}

static const GameDriver g_mikie_driver = {
    .id                  = "mikie",
    .title               = "Mikie (Konami)",
    .default_cfg         = "games/mikie/mikie.cfg",
    .default_rom_dir     = "rom/mikie",
    .default_missing     = "faltantes_mikie.txt",
    .default_quicksave   = "quicksave_mikie.bin",
    .default_shot        = "screenshot_mikie.ppm",
    .fb_w                = MIKIE_FB_W,
    .fb_h                = MIKIE_FB_H,
    .target_hz           = MIKIE_TARGET_HZ,
    .cycles_per_frame    = MIKIE_CYCLES_PER_FRAME,
    .state_magic         = MIKIE_STATE_MAGIC,
    .state_version       = MIKIE_STATE_VERSION,
    .load_roms           = mk_load_roms,
    .apply_config        = mk_apply_config,
    .set_inputs          = mk_set_inputs,
    .audio_open          = mikie_audio_open,
    .audio_close         = mikie_audio_close,
    .audio_set_muted     = mikie_audio_set_muted,
    .audio_is_muted      = mikie_audio_is_muted,
    .audio_clear_buffers = mikie_audio_clear_buffers,
    .audio_catchup       = mikie_audio_catchup,
    .audio_submit        = mikie_audio_submit,
    .audio_set_speed     = mikie_audio_set_speed,
    .get_framebuffer     = mk_get_framebuffer,
    .save_ppm            = mk_save_ppm,
    .state_size          = mk_state_size,
    .save_state          = mk_save_state,
    .print_test_stats    = mk_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "Headbutt (Button 1)",
    .btn2_label          = "Shout (Button 2)",
    .has_difficulty      = 1,
    .reset_m6809         = mk_reset_m6809,
    .run_frame_m6809     = mk_run_frame_m6809,
    .on_vblank_m6809     = mk_on_vblank_m6809,
    .render_frame_m6809  = mk_render_frame_m6809,
    .load_state_m6809    = mk_load_state_m6809,
};

const GameDriver *game_get_driver(void) {
    return &g_mikie_driver;
}

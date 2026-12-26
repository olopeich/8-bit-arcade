#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Iron Horse timing from MAME src/mame/konami/ironhors.cpp:833-837:
 *   XTAL         = 18.432 MHz
 *   MC6809E      = XTAL / 12 = 1.536 MHz
 *   Pixel clock  = XTAL / 3  = 6.144 MHz, HTOTAL=384, VTOTAL=264 -> 60.60606 Hz
 *   Cycles/frame = (384 * 264) / 4 = 25,344
 */
#define IRONHORS_CYCLES_PER_FRAME 25344u
#define IRONHORS_TARGET_HZ        (18432000.0 / (3.0 * 384.0 * 264.0))

#define IRONHORS_STATE_MAGIC   0x54534849u /* "IHST" little-endian */
#define IRONHORS_STATE_VERSION 1u

typedef struct {
    uint8_t           zp_ram[0x00E0];   /* 0x0000..0x00DF */
    uint8_t           main_ram[0x2000]; /* 0x2000..0x3FFF */
    IronhorsHWState   hw;
    IronhorsAudioSave audio;
} IronhorsStateBlob;

static uint8_t       g_rom[0xC000]; /* 0x4000..0xFFFF (48 KB) */
static IronhorsHW    g_hw;
static IronhorsVideo g_video;
static IronhorsAudio g_audio;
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

static uint8_t ih_dsw1_from_cfg(const DkongConfig *cfg) {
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

static uint8_t ih_dsw2_from_cfg(const DkongConfig *cfg) {
    /* MAME ironhors.cpp:641-662 (active-LOW):
     *   0x03 Lives (3=2, 2=3, 1=5, 0=7)
     *   0x04 Cabinet (0=Upright, 4=Cocktail)
     *   0x18 Bonus (18=30K 70K+, 10=40K 80K+, 08=40K, 00=50K)
     *   0x60 Difficulty (60=Easy, 40=Normal, 20=Hard, 00=Very Hard)
     *   0x80 Demo Sounds (0=On, 80=Off)
     */
    uint8_t lives = 0x02u;
    uint8_t cab   = 0x00u;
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
            default: diff = 0x40u; break;
        }
    }
    return (uint8_t)(diff | bonus | cab | lives); /* Demo Sounds ON (bit 7 = 0) */
}

static int ih_load_roms(const char *rom_dir) {
    if (!load_exact(rom_dir, "13c_h03.bin", &g_rom[0x0000], 0x8000) ||
        !load_exact(rom_dir, "12c_h02.bin", &g_rom[0x8000], 0x4000)) {
        return 0;
    }
    ironhors_audio_bind(&g_audio);
    if (!ironhors_audio_load_roms(&g_audio, rom_dir)) {
        return 0;
    }
    return ironhors_video_load_roms(&g_video, rom_dir);
}

static void ih_apply_config(const DkongConfig *cfg) {
    g_hw.dsw1 = ih_dsw1_from_cfg(cfg);
    g_hw.dsw2 = ih_dsw2_from_cfg(cfg);
    g_hw.dsw3 = 0xFEu; /* Flip OFF, Upright Single, Power/Attack/Squat */
}

static void ih_reset_m6809(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu, 0, sizeof(*cpu));
    memcpy(&cpu->mem[0x4000], g_rom, sizeof(g_rom));

    ironhors_hw_reset(&g_hw);
    ironhors_audio_bind(&g_audio);
    ironhors_audio_reset(&g_audio);
    g_hw.audio = &g_audio;
    ih_apply_config(cfg);
    ironhors_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    m6809_reset(cpu);
}

static void ih_set_inputs(const GameInputs *in) {
    /* MAME ironhors.cpp:627-686 (active-LOW, Konami 4-way, P1/P2 btn3 swapped!) */
    uint8_t sys = 0xFFu;
    if (in->coin)   sys &= (uint8_t)~0x01u;
    if (in->start1) sys &= (uint8_t)~0x08u;
    if (in->start2) sys &= (uint8_t)~0x10u;

    uint8_t p1 = 0xFFu;
    if (in->left)    p1 &= (uint8_t)~0x01u;
    if (in->right)   p1 &= (uint8_t)~0x02u;
    if (in->up)      p1 &= (uint8_t)~0x04u;
    if (in->down)    p1 &= (uint8_t)~0x08u;
    if (in->jump)    p1 &= (uint8_t)~0x10u; /* Button 1: Punch / Attack */
    if (in->button2) p1 &= (uint8_t)~0x20u; /* Button 2: Jump / Power */

    uint8_t p2 = 0xFFu;
    if (in->button3) p2 &= (uint8_t)~0x40u; /* P1 Button 3 mapped to P2 bit 6 */

    g_hw.system_in = sys;
    g_hw.p1_in     = p1;
    g_hw.p2_in     = p2;
}

static void ih_run_frame_m6809(M6809CPU *cpu, uint64_t target_cycles) {
    ironhors_hw_run_frame(cpu, &g_hw, target_cycles);
}

static void ih_on_vblank_m6809(M6809CPU *cpu) {
    (void)cpu; /* FIRQ and NMI are scanline-driven inside ironhors_hw_run_frame */
}

static void ih_render_frame_m6809(const M6809CPU *cpu) {
    ironhors_video_render(&g_video, cpu->mem, &g_hw);
}

static const uint32_t *ih_get_framebuffer(void) {
    return g_video.fb;
}

static int ih_save_ppm(const char *path) {
    return ironhors_video_save_ppm(&g_video, path);
}

static size_t ih_state_size(void) {
    return sizeof(IronhorsStateBlob);
}

static int ih_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(IronhorsStateBlob)) {
        return 0;
    }
    IronhorsStateBlob *st = (IronhorsStateBlob *)dst;
    memcpy(st->zp_ram,   &g_last_cpu->mem[0x0000], sizeof(st->zp_ram));
    memcpy(st->main_ram, &g_last_cpu->mem[0x2000], sizeof(st->main_ram));
    st->hw = g_hw.state;
    ironhors_audio_save(&g_audio, &st->audio);
    return 1;
}

static int ih_load_state_m6809(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(IronhorsStateBlob)) {
        return 0;
    }
    const IronhorsStateBlob *st = (const IronhorsStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0000], st->zp_ram,   sizeof(st->zp_ram));
    memcpy(&cpu->mem[0x2000], st->main_ram, sizeof(st->main_ram));
    memcpy(&cpu->mem[0x4000], g_rom,        sizeof(g_rom));

    g_hw.state = st->hw;
    ih_apply_config(cfg);
    g_hw.system_in = 0xFFu;
    g_hw.p1_in     = 0xFFu;
    g_hw.p2_in     = 0xFFu;
    ironhors_audio_bind(&g_audio);
    ironhors_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    ironhors_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void ih_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("firq=%llu nmi=%llu snd_irq=%llu ym_wr=%llu ym_ko=%llu snd_miss=%llu peak=%d",
           (unsigned long long)g_hw.state.firq_count,
           (unsigned long long)g_hw.state.nmi_count,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.ym.reg_writes,
           (unsigned long long)g_audio.ym.key_ons,
           (unsigned long long)g_audio.snd_missing,
           (int)g_audio.peak_sample);
}

static const GameDriver g_ironhors_driver = {
    .id                  = "ironhors",
    .title               = "Iron Horse (Konami, version H)",
    .default_cfg         = "games/ironhors/ironhors.cfg",
    .default_rom_dir     = "rom/ironhors",
    .default_missing     = "faltantes_ironhors.txt",
    .default_quicksave   = "quicksave_ironhors.bin",
    .default_shot        = "screenshot_ironhors.ppm",
    .fb_w                = IRONHORS_FB_W,
    .fb_h                = IRONHORS_FB_H,
    .target_hz           = IRONHORS_TARGET_HZ,
    .cycles_per_frame    = IRONHORS_CYCLES_PER_FRAME,
    .state_magic         = IRONHORS_STATE_MAGIC,
    .state_version       = IRONHORS_STATE_VERSION,
    .load_roms           = ih_load_roms,
    .apply_config        = ih_apply_config,
    .set_inputs          = ih_set_inputs,
    .audio_open          = ironhors_audio_open,
    .audio_close         = ironhors_audio_close,
    .audio_set_muted     = ironhors_audio_set_muted,
    .audio_is_muted      = ironhors_audio_is_muted,
    .audio_clear_buffers = ironhors_audio_clear_buffers,
    .audio_catchup       = ironhors_audio_catchup,
    .audio_submit        = ironhors_audio_submit,
    .audio_set_speed     = ironhors_audio_set_speed,
    .get_framebuffer     = ih_get_framebuffer,
    .save_ppm            = ih_save_ppm,
    .state_size          = ih_state_size,
    .save_state          = ih_save_state,
    .print_test_stats    = ih_print_test_stats,
    .num_buttons         = 3,
    .btn1_label          = "Punch / Attack (Button 1)",
    .btn2_label          = "Jump / Power (Button 2)",
    .btn3_label          = "Squat / Whip (Button 3)",
    .has_difficulty      = 1,
    .reset_m6809         = ih_reset_m6809,
    .run_frame_m6809     = ih_run_frame_m6809,
    .on_vblank_m6809     = ih_on_vblank_m6809,
    .render_frame_m6809  = ih_render_frame_m6809,
    .load_state_m6809    = ih_load_state_m6809,
};

const GameDriver *game_get_driver(void) {
    return &g_ironhors_driver;
}

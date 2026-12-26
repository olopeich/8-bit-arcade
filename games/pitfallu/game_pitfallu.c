#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Pitfall II (not encrypted, Sega System 1 sys1pio) timing from MAME system1.cpp:
 *   MASTER_CLOCK = 20 MHz, Main Z80 = 4.000 MHz (MASTER/5)
 *   PIXEL_CLOCK  = 10 MHz (MASTER/2), HTOTAL = 640, VTOTAL = 260 -> 60.096154 Hz
 *   66,560 Z80 cycles per frame (260 lines x 256 cycles/line)
 */
#define PITFALLU_CYCLES_PER_FRAME 66560u
#define PITFALLU_TARGET_HZ        (20000000.0 / (2.0 * 640.0 * 260.0))

#define PITFALLU_STATE_MAGIC   0x54534650u /* "PFST" little-endian */
#define PITFALLU_STATE_VERSION 1u

typedef struct {
    uint8_t           ram[0x3000]; /* 0xC000..0xEFFF: work + sprite + palette + video RAM */
    PitfalluHW        hw;
    PitfalluAudioSave audio;
} PitfalluStateBlob;

static uint8_t       g_rom_backup[0xC000]; /* 48 KB unencrypted Z80 ROM */
static PitfalluHW    g_hw;
static PitfalluVideo g_video;
static PitfalluAudio g_audio;
static Z80CPU       *g_last_cpu = NULL;

static uint8_t pitfallu_swa_from_cfg(const DkongConfig *cfg) {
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

static uint8_t pitfallu_swb_from_cfg(const DkongConfig *cfg) {
    /* SWB (active-LOW DIPs, MAME system1.cpp pitfall2u):
     *   bit 0:    Cabinet (1=Upright, 0=Cocktail)
     *   bits 1-2: Lives (0x06=3, 0x04=4, 0x02=5, 0x00=Infinite)
     *   bits 3-4: Starting Stage (0x18=1, 0x10=2, 0x08=3, 0x00=4)
     *   bit 5:    Allow Continue (0x00=Yes, 0x20=No)
     *   bit 6:    Time (0x40=3 Minutes, 0x00=2 Minutes)
     *   bit 7:    Unused (0x80)
     */
    if (!cfg) {
        return 0xDFu;
    }
    uint8_t v = 0xD8u; /* Starting Stage=1 (0x18), Continue=Yes (0x00), Time=3 min (0x40), Unused (0x80) */
    if (cfg->cabinet) v |= 0x01u; /* 1=Upright, 0=Cocktail */
    switch (cfg->lives) {
        case 3:  v |= 0x06u; break; /* 3 lives */
        case 4:  v |= 0x04u; break; /* 4 lives */
        case 5:  v |= 0x02u; break; /* 5 lives */
        case 6:  v |= 0x00u; break; /* Infinite */
        default: v |= 0x06u; break;
    }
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

static int pitfallu_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "epr-6623.116",  &g_rom_backup[0x0000u], 0x4000u)) return 0;
    if (!load_rom_exact(rom_dir, "epr-6624a.109", &g_rom_backup[0x4000u], 0x4000u)) return 0;
    if (!load_rom_exact(rom_dir, "epr-6625.96",   &g_rom_backup[0x8000u], 0x4000u)) return 0;

    if (!pitfallu_video_load_roms(&g_video, rom_dir)) return 0;
    if (!pitfallu_audio_load_roms(&g_audio, rom_dir)) return 0;

    /* Bind audio context immediately so win_main.c can open waveOut before reset() */
    pitfallu_audio_bind(&g_audio);
    return 1;
}

static void pitfallu_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    z80_reset(cpu);
    cpu->im = 1u;
    cpu->irq_vec = 0x0038u;

    pitfallu_hw_init(&g_hw);
    g_hw.swa = pitfallu_swa_from_cfg(cfg);
    g_hw.swb = pitfallu_swb_from_cfg(cfg);

    pitfallu_audio_bind(&g_audio);
    pitfallu_audio_reset(&g_audio);
    g_hw.audio = &g_audio;
    g_hw.video = &g_video;

    pitfallu_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void pitfallu_apply_config(const DkongConfig *cfg) {
    g_hw.swa = pitfallu_swa_from_cfg(cfg);
    g_hw.swb = pitfallu_swb_from_cfg(cfg);
}

static void pitfallu_set_inputs(const GameInputs *in) {
    /* MAME system1.cpp system1_generic / pitfall2u (active-LOW):
     *   P1:     0x02=Btn2, 0x04=Btn1 (Jump), 0x10=Down, 0x20=Up, 0x40=Right, 0x80=Left
     *   SYSTEM: 0x01=Coin1, 0x10=Start1, 0x20=Start2
     */
    uint8_t p1 = 0xFFu;
    if (in->button2) p1 &= (uint8_t)~0x02u;
    if (in->jump)    p1 &= (uint8_t)~0x04u;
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

static void pitfallu_run_frame(Z80CPU *cpu, uint64_t target_cycles) {
    pitfallu_hw_run_frame(cpu, &g_hw, target_cycles);
}

static void pitfallu_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* VBlank IRQ and collision render occur at scanline 224 inside pitfallu_hw_run_frame */
}

static void pitfallu_render_frame(const Z80CPU *cpu) {
    if (g_hw.last_rendered_line < PITFALLU_FB_H) {
        pitfallu_video_render_lines(&g_video, cpu, &g_hw, g_hw.last_rendered_line, PITFALLU_FB_H);
        g_hw.last_rendered_line = PITFALLU_FB_H;
    }
}

static const uint32_t *pitfallu_get_framebuffer(void) {
    return g_video.fb;
}

static int pitfallu_save_ppm(const char *path) {
    return pitfallu_video_save_ppm(&g_video, path);
}

static size_t pitfallu_state_size(void) {
    return sizeof(PitfalluStateBlob);
}

static int pitfallu_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(PitfalluStateBlob)) {
        return 0;
    }
    PitfalluStateBlob *st = (PitfalluStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, &g_last_cpu->mem[0xC000u], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    st->hw.video = NULL;
    pitfallu_audio_save(&g_audio, &st->audio);
    return 1;
}

static int pitfallu_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(PitfalluStateBlob)) {
        return 0;
    }
    const PitfalluStateBlob *st = (const PitfalluStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    memcpy(&cpu->mem[0xC000u], st->ram, sizeof(st->ram));

    g_hw = st->hw;
    g_hw.swa       = pitfallu_swa_from_cfg(cfg);
    g_hw.swb       = pitfallu_swb_from_cfg(cfg);
    g_hw.p1        = 0xFFu;
    g_hw.p2        = 0xFFu;
    g_hw.system_in = 0xFFu;

    pitfallu_audio_bind(&g_audio);
    pitfallu_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    g_hw.video = &g_video;

    pitfallu_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void pitfallu_print_test_stats(uint64_t frames, double elapsed) {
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

static const GameDriver g_pitfallu_driver = {
    .id                  = "pitfallu",
    .title               = "Pitfall II (not encrypted)",
    .default_cfg         = "games/pitfallu/pitfallu.cfg",
    .default_rom_dir     = "rom/pitfallu",
    .default_missing     = "faltantes_pitfallu.txt",
    .default_quicksave   = "quicksave_pitfallu.bin",
    .default_shot        = "screenshot_pitfallu.ppm",
    .fb_w                = PITFALLU_FB_W,
    .fb_h                = PITFALLU_FB_H,
    .target_hz           = PITFALLU_TARGET_HZ,
    .cycles_per_frame    = PITFALLU_CYCLES_PER_FRAME,
    .state_magic         = PITFALLU_STATE_MAGIC,
    .state_version       = PITFALLU_STATE_VERSION,
    .num_buttons         = 1,
    .btn1_label          = "Jump",
    .btn2_label          = NULL,
    .has_difficulty      = 0,
    .load_roms           = pitfallu_load_roms,
    .reset               = pitfallu_reset,
    .apply_config        = pitfallu_apply_config,
    .set_inputs          = pitfallu_set_inputs,
    .run_frame_z80       = pitfallu_run_frame,
    .on_vblank           = pitfallu_on_vblank,
    .audio_open          = pitfallu_audio_open,
    .audio_close         = pitfallu_audio_close,
    .audio_set_muted     = pitfallu_audio_set_muted,
    .audio_is_muted      = pitfallu_audio_is_muted,
    .audio_clear_buffers = pitfallu_audio_clear_buffers,
    .audio_catchup       = pitfallu_audio_catchup,
    .audio_submit        = pitfallu_audio_submit,
    .audio_set_speed     = pitfallu_audio_set_speed,
    .render_frame        = pitfallu_render_frame,
    .get_framebuffer     = pitfallu_get_framebuffer,
    .save_ppm            = pitfallu_save_ppm,
    .state_size          = pitfallu_state_size,
    .save_state          = pitfallu_save_state,
    .load_state          = pitfallu_load_state,
    .print_test_stats    = pitfallu_print_test_stats,
};

const GameDriver *game_get_driver(void) {
    return &g_pitfallu_driver;
}

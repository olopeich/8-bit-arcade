#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Choplifter (unprotected, Sega System 2 sys2row) timing from MAME system1.cpp:
 *   MASTER_CLOCK = 20 MHz, Main Z80 = 4.000 MHz (MASTER/5)
 *   PIXEL_CLOCK  = 10 MHz (MASTER/2), HTOTAL = 640, VTOTAL = 260 -> 60.096154 Hz
 *   66,560 Z80 cycles per frame (260 lines x 256 cycles/line)
 */
#define CHPLFTB_CYCLES_PER_FRAME 66560u
#define CHPLFTB_TARGET_HZ        (20000000.0 / (2.0 * 640.0 * 260.0))

#define CHPLFTB_STATE_MAGIC   0x54534C43u /* "CLST" little-endian */
#define CHPLFTB_STATE_VERSION 1u

typedef struct {
    uint8_t          ram[0x2000]; /* 0xC000..0xDFFF: work + sprite + palette RAM */
    ChplftbHW        hw;          /* includes 16 KB banked VRAM + rom_bank + PPI */
    ChplftbAudioSave audio;
} ChplftbStateBlob;

static uint8_t      g_rom_fixed[0x8000]; /* 32 KB fixed Z80 ROM (0x0000..0x7FFF) */
static ChplftbHW    g_hw;
static ChplftbVideo g_video;
static ChplftbAudio g_audio;
static Z80CPU      *g_last_cpu = NULL;

static uint8_t chplftb_swb_from_cfg(const DkongConfig *cfg) {
    /* SWB on Choplifter = Coin A/B (active-LOW, swapped vs System 1): 0xFF = 1C/1C */
    uint8_t c = 0x0Fu;
    if (cfg) {
        switch (cfg->coinage) {
            case 0: c = 0x0Fu; break; /* 1C_1C */
            case 1: c = 0x09u; break; /* 2C_1C */
            case 2: c = 0x08u; break; /* 3C_1C */
            case 3: c = 0x07u; break; /* 4C_1C */
            case 4: c = 0x07u; break; /* 4C_1C (max on System 2) */
            case 5: c = 0x0Eu; break; /* 1C_2C */
            case 6: c = 0x0Du; break; /* 1C_3C */
            case 7: c = 0x0Cu; break; /* 1C_4C */
            default: c = 0x0Fu; break;
        }
    }
    return (uint8_t)(c | (c << 4));
}

static uint8_t chplftb_swa_from_cfg(const DkongConfig *cfg) {
    /* SWA on Choplifter (MAME system1.cpp INPUT_PORTS_START( choplift )):
     *   bit 0:    Cabinet (0=Upright, 1=Cocktail — INVERTED vs Pitfall II!)
     *   bit 1:    Demo Sounds (0=On, 2=Off)
     *   bits 2-3: Lives (0x08=2, 0x0C=3, 0x04=4, 0x00=Free Play)
     *   bit 4:    Bonus Life (0x10=20k/70k/120k/170k, 0x00=50k/100k/150k/200k)
     *   bit 5:    Difficulty (0x20=Easy, 0x00=Hard)
     *   bits 6-7: Unused (0xC0)
     */
    if (!cfg) {
        return 0xDCu; /* Upright, Demo On, 3 lives, 20k bonus, Hard */
    }
    uint8_t v = 0xD0u; /* Demo On, 20k bonus, unused bits high */
    if (!cfg->cabinet) v |= 0x01u; /* cfg->cabinet: 1=Upright (0), 0=Cocktail (1) */
    switch (cfg->lives) {
        case 2:  v |= 0x08u; break;
        case 3:  v |= 0x0Cu; break;
        case 4:  v |= 0x04u; break;
        case 5:
        case 6:  v |= 0x04u; break;
        default: v |= 0x0Cu; break;
    }
    if (cfg->difficulty == 0) v |= 0x20u; /* Easy */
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

static int chplftb_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "epr-7152.90", g_rom_fixed, sizeof(g_rom_fixed))) return 0;
    if (!chplftb_hw_load_roms(rom_dir)) return 0;
    if (!chplftb_video_load_roms(&g_video, rom_dir)) return 0;
    if (!chplftb_audio_load_roms(&g_audio, rom_dir)) return 0;

    /* Bind audio context immediately so win_main.c can open waveOut before reset() */
    chplftb_audio_bind(&g_audio);
    return 1;
}

static void chplftb_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_fixed, sizeof(g_rom_fixed));
    z80_reset(cpu);
    cpu->im = 1u;
    cpu->irq_vec = 0x0038u;

    chplftb_hw_init(&g_hw);
    g_hw.swa = chplftb_swa_from_cfg(cfg);
    g_hw.swb = chplftb_swb_from_cfg(cfg);

    chplftb_audio_bind(&g_audio);
    chplftb_audio_reset(&g_audio);
    g_hw.audio = &g_audio;
    g_hw.video = &g_video;

    chplftb_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void chplftb_apply_config(const DkongConfig *cfg) {
    g_hw.swa = chplftb_swa_from_cfg(cfg);
    g_hw.swb = chplftb_swb_from_cfg(cfg);
}

static void chplftb_set_inputs(const GameInputs *in) {
    /* MAME system1.cpp system1_generic / choplift (active-LOW):
     *   P1:     0x02=Btn2 (Turn), 0x04=Btn1 (Fire), 0x10=Down, 0x20=Up, 0x40=Right, 0x80=Left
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

static void chplftb_run_frame(Z80CPU *cpu, uint64_t target_cycles) {
    chplftb_hw_run_frame(cpu, &g_hw, target_cycles);
}

static void chplftb_on_vblank(Z80CPU *cpu) {
    (void)cpu; /* VBlank IRQ and collision render occur at scanline 224 inside chplftb_hw_run_frame */
}

static void chplftb_render_frame(const Z80CPU *cpu) {
    if (g_hw.last_rendered_line < CHPLFTB_FB_H) {
        chplftb_video_render_lines(&g_video, cpu, &g_hw, g_hw.last_rendered_line, CHPLFTB_FB_H);
        g_hw.last_rendered_line = CHPLFTB_FB_H;
    }
}

static const uint32_t *chplftb_get_framebuffer(void) {
    return g_video.fb;
}

static int chplftb_save_ppm(const char *path) {
    return chplftb_video_save_ppm(&g_video, path);
}

static size_t chplftb_state_size(void) {
    return sizeof(ChplftbStateBlob);
}

static int chplftb_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(ChplftbStateBlob)) {
        return 0;
    }
    ChplftbStateBlob *st = (ChplftbStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, &g_last_cpu->mem[0xC000u], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    st->hw.video = NULL;
    chplftb_audio_save(&g_audio, &st->audio);
    return 1;
}

static int chplftb_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                              const void *src, size_t size) {
    if (size != sizeof(ChplftbStateBlob)) {
        return 0;
    }
    const ChplftbStateBlob *st = (const ChplftbStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_fixed, sizeof(g_rom_fixed));
    memcpy(&cpu->mem[0xC000u], st->ram, sizeof(st->ram));

    g_hw = st->hw;
    g_hw.swa       = chplftb_swa_from_cfg(cfg);
    g_hw.swb       = chplftb_swb_from_cfg(cfg);
    g_hw.p1        = 0xFFu;
    g_hw.p2        = 0xFFu;
    g_hw.system_in = 0xFFu;

    chplftb_audio_bind(&g_audio);
    chplftb_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    g_hw.video = &g_video;

    chplftb_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void chplftb_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("vb=%llu bk=%llu ramx=%llu | ppi=%llu snd_irq=%llu snd_nmi=%llu sn1=%llu sn2=%llu mute=%u snd_miss=%llu peak=%d",
           (unsigned long long)g_hw.vblank_irqs,
           (unsigned long long)g_hw.bank_switches,
           (unsigned long long)g_hw.ram_exec_hits,
           (unsigned long long)g_hw.ppi_sound_writes,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.snd_nmis,
           (unsigned long long)g_audio.sn1.st.writes,
           (unsigned long long)g_audio.sn2.st.writes,
           (unsigned)g_audio.hw_mute,
           (unsigned long long)g_audio.snd_missing,
           (int)g_audio.peak_sample);
}

static const GameDriver g_chplftb_driver = {
    .id                  = "chplftb",
    .title               = "Choplifter (unprotected)",
    .default_cfg         = "games/chplftb/chplftb.cfg",
    .default_rom_dir     = "rom/chplftb",
    .default_missing     = "faltantes_chplftb.txt",
    .default_quicksave   = "quicksave_chplftb.bin",
    .default_shot        = "screenshot_chplftb.ppm",
    .fb_w                = CHPLFTB_FB_W,
    .fb_h                = CHPLFTB_FB_H,
    .target_hz           = CHPLFTB_TARGET_HZ,
    .cycles_per_frame    = CHPLFTB_CYCLES_PER_FRAME,
    .state_magic         = CHPLFTB_STATE_MAGIC,
    .state_version       = CHPLFTB_STATE_VERSION,
    .num_buttons         = 2,
    .btn1_label          = "Fire",
    .btn2_label          = "Turn",
    .has_difficulty      = 1,
    .load_roms           = chplftb_load_roms,
    .reset               = chplftb_reset,
    .apply_config        = chplftb_apply_config,
    .set_inputs          = chplftb_set_inputs,
    .run_frame_z80       = chplftb_run_frame,
    .on_vblank           = chplftb_on_vblank,
    .audio_open          = chplftb_audio_open,
    .audio_close         = chplftb_audio_close,
    .audio_set_muted     = chplftb_audio_set_muted,
    .audio_is_muted      = chplftb_audio_is_muted,
    .audio_clear_buffers = chplftb_audio_clear_buffers,
    .audio_catchup       = chplftb_audio_catchup,
    .audio_submit        = chplftb_audio_submit,
    .audio_set_speed     = chplftb_audio_set_speed,
    .render_frame        = chplftb_render_frame,
    .get_framebuffer     = chplftb_get_framebuffer,
    .save_ppm            = chplftb_save_ppm,
    .state_size          = chplftb_state_size,
    .save_state          = chplftb_save_state,
    .load_state          = chplftb_load_state,
    .print_test_stats    = chplftb_print_test_stats,
};

const GameDriver *game_get_driver(void) {
    return &g_chplftb_driver;
}

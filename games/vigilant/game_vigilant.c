#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Vigilante (Irem M75) timing from MAME vigilant.cpp:1221-1231:
 *   Main Z80 = 3,579,545 Hz
 *   Screen   = 18,432,000 / 3 / (384 * 284) = 56.338028 Hz
 */
#define VIGILANT_CPU_HZ           3579545.0
#define VIGILANT_TARGET_HZ        ((18432000.0 / 3.0) / (384.0 * 284.0))
#define VIGILANT_CYCLES_PER_FRAME ((uint64_t)(VIGILANT_CPU_HZ / VIGILANT_TARGET_HZ))
#define VIGILANT_STATE_MAGIC      0x49474956u /* "VIGI" little-endian */
#define VIGILANT_STATE_VERSION    1u

typedef struct {
    uint8_t           spr_c000[0x0100];
    uint8_t           pal_c800[0x0800];
    uint8_t           vram_d000[0x1000];
    uint8_t           ram_e000[0x1000];
    VigilantHW        hw;
    VigilantAudioSave audio;
} VigilantStateBlob;

static uint8_t       g_main_rom[0x8000];
static uint8_t       g_maindata[0x10000];
static VigilantHW    g_hw;
static VigilantVideo g_video;
static VigilantAudio g_audio;
static Z80CPU       *g_last_cpu = NULL;

static uint8_t vigilant_dsw1_from_cfg(const DkongConfig *cfg) {
    /* DSW1 (vigilant.cpp:854-869, iremipt.h:240-260, active-low):
     *   bits 0-1: Lives (0x02=2, 0x03=3, 0x01=4, 0x00=5)
     *   bit 2   : Difficulty (0x04=Normal, 0x00=Hard)
     *   bit 3   : Decrease of Energy (0x08=Slow, 0x00=Fast)
     *   bits 4-7: Coinage Mode 1
     */
    if (!cfg) return 0xFFu;
    uint8_t v = 0x08u; /* Energy decrease: Slow */
    switch (cfg->lives) {
        case 2:  v |= 0x02u; break;
        case 3:  v |= 0x03u; break;
        case 4:  v |= 0x01u; break;
        case 5:
        case 6:  v |= 0x00u; break;
        default: v |= 0x03u; break;
    }
    if (cfg->difficulty < 2) {
        v |= 0x04u; /* Normal */
    }
    switch (cfg->coinage) {
        case 0:  v |= 0xF0u; break; /* 1C/1C */
        case 1:  v |= 0xE0u; break; /* 2C/1C */
        case 2:  v |= 0xD0u; break; /* 3C/1C */
        case 3:  v |= 0xC0u; break; /* 4C/1C */
        case 4:  v |= 0xB0u; break; /* 5C/1C */
        case 5:  v |= 0x90u; break; /* 1C/2C */
        case 6:  v |= 0x80u; break; /* 1C/3C */
        case 7:  v |= 0x70u; break; /* 1C/4C */
        default: v |= 0xF0u; break;
    }
    return v;
}

static uint8_t vigilant_dsw2_from_cfg(const DkongConfig *cfg) {
    /* DSW2 (vigilant.cpp:871-891):
     *   bit 0: Flip Screen (1=Off)
     *   bit 1: Cabinet (0=Upright, 1=Cocktail)
     *   bit 2: Coin Mode (1=Mode 1)
     *   bit 3: Demo Sounds (1=On)
     *   bit 4: Allow Continue (1=Yes)
     *   bit 5: Stop Mode (1=Off)
     *   bit 6: Invulnerability (1=Off)
     *   bit 7: Unknown (1=Off)
     */
    if (!cfg) return 0xFDu;
    uint8_t v = 0xFDu;
    if (cfg->cabinet == 0) v |= 0x02u; /* Cocktail */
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

static int vigilant_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "g07_c03.bin", g_main_rom, sizeof(g_main_rom))) return 0;
    if (!load_rom_exact(rom_dir, "j07_c04.bin", g_maindata, sizeof(g_maindata))) return 0;
    if (!vigilant_video_load_roms(&g_video, rom_dir)) return 0;
    if (!vigilant_audio_load_roms(&g_audio, rom_dir)) return 0;
    vigilant_audio_bind(&g_audio);
    return 1;
}

static void vigilant_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_main_rom, sizeof(g_main_rom));
    z80_reset(cpu);

    vigilant_hw_init(&g_hw);
    g_hw.dsw1 = vigilant_dsw1_from_cfg(cfg);
    g_hw.dsw2 = vigilant_dsw2_from_cfg(cfg);
    g_hw.maindata = g_maindata;
    vigilant_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    vigilant_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void vigilant_apply_config(const DkongConfig *cfg) {
    g_hw.dsw1 = vigilant_dsw1_from_cfg(cfg);
    g_hw.dsw2 = vigilant_dsw2_from_cfg(cfg);
}

static void vigilant_set_inputs(const GameInputs *in) {
    /* Active-low inputs matching MAME vigilant.cpp:820-852 */
    uint8_t in0 = 0xFFu;
    uint8_t in1 = 0xFFu;

    if (in) {
        if (in->start1) in0 &= (uint8_t)~0x01u;
        if (in->start2) in0 &= (uint8_t)~0x02u;

        if (in->coin && !g_hw.coin_prev) {
            g_hw.coin_pulse = 3u;
        }
        g_hw.coin_prev = in->coin ? 1u : 0u;
        if (g_hw.coin_pulse > 0u) {
            in0 &= (uint8_t)~0x08u; /* Coin 1 */
            g_hw.coin_pulse--;
        }

        if (in->right)   in1 &= (uint8_t)~0x01u;
        if (in->left)    in1 &= (uint8_t)~0x02u;
        if (in->down)    in1 &= (uint8_t)~0x04u;
        if (in->up)      in1 &= (uint8_t)~0x08u;
        if (in->button2) in1 &= (uint8_t)~0x20u; /* Button 2: Kick */
        if (in->jump)    in1 &= (uint8_t)~0x80u; /* Button 1: Punch */
    }

    g_hw.in0 = in0;
    g_hw.in1 = in1;
    g_hw.in2 = 0xFFu;
}

static void vigilant_on_vblank(Z80CPU *cpu) {
    g_hw.main_irqs++;
    cpu->irq_vec = 0x0038u;
    cpu->irq_pending = 1u;
}

static void vigilant_render_frame(const Z80CPU *cpu) {
    vigilant_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *vigilant_get_framebuffer(void) {
    return g_video.fb;
}

static int vigilant_save_ppm(const char *path) {
    return vigilant_video_save_ppm(&g_video, path);
}

static size_t vigilant_state_size(void) {
    return sizeof(VigilantStateBlob);
}

static int vigilant_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(VigilantStateBlob)) {
        return 0;
    }
    VigilantStateBlob *st = (VigilantStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->spr_c000,  &g_last_cpu->mem[0xC000], sizeof(st->spr_c000));
    memcpy(st->pal_c800,  &g_last_cpu->mem[0xC800], sizeof(st->pal_c800));
    memcpy(st->vram_d000, &g_last_cpu->mem[0xD000], sizeof(st->vram_d000));
    memcpy(st->ram_e000,  &g_last_cpu->mem[0xE000], sizeof(st->ram_e000));
    st->hw = g_hw;
    st->hw.maindata = NULL;
    st->hw.audio = NULL;
    vigilant_audio_save(&g_audio, &st->audio);
    return 1;
}

static int vigilant_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(VigilantStateBlob)) {
        return 0;
    }
    const VigilantStateBlob *st = (const VigilantStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_main_rom, sizeof(g_main_rom));
    memcpy(&cpu->mem[0xC000], st->spr_c000,  sizeof(st->spr_c000));
    memcpy(&cpu->mem[0xC800], st->pal_c800,  sizeof(st->pal_c800));
    memcpy(&cpu->mem[0xD000], st->vram_d000, sizeof(st->vram_d000));
    memcpy(&cpu->mem[0xE000], st->ram_e000,  sizeof(st->ram_e000));

    g_hw = st->hw;
    g_hw.dsw1 = vigilant_dsw1_from_cfg(cfg);
    g_hw.dsw2 = vigilant_dsw2_from_cfg(cfg);
    g_hw.in0  = 0xFFu;
    g_hw.in1  = 0xFFu;
    g_hw.in2  = 0xFFu;
    g_hw.coin_prev  = 0u;
    g_hw.coin_pulse = 0u;
    g_hw.maindata = g_maindata;
    vigilant_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    vigilant_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void vigilant_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu cmd=%llu bsw=%llu | snd_irq=%llu snd_nmi=%llu lrd=%llu lack=%llu dac=%llu ym_wr=%llu peak=%d snd_miss=%llu",
           (unsigned long long)g_hw.main_irqs,
           (unsigned long long)g_hw.snd_cmds,
           (unsigned long long)g_hw.bank_switches,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.snd_nmis,
           (unsigned long long)g_audio.latch_rd,
           (unsigned long long)g_audio.latch_ack,
           (unsigned long long)g_audio.dac_wr,
           (unsigned long long)g_audio.ym.reg_writes,
           (int)g_audio.peak_sample,
           (unsigned long long)g_audio.snd_missing);
}

static const GameDriver g_vigilant_driver = {
    .id                  = "vigilant",
    .title               = "Vigilante (bootleg, Irem 1988)",
    .default_cfg         = "games/vigilant/vigilant.cfg",
    .default_rom_dir     = "rom/vigilant",
    .default_missing     = "faltantes_vigilant.txt",
    .default_quicksave   = "quicksave_vigilant.bin",
    .default_shot        = "screenshot_vigilant.ppm",
    .fb_w                = VIGILANT_FB_W,
    .fb_h                = VIGILANT_FB_H,
    .target_hz           = VIGILANT_TARGET_HZ,
    .cycles_per_frame    = VIGILANT_CYCLES_PER_FRAME,
    .state_magic         = VIGILANT_STATE_MAGIC,
    .state_version       = VIGILANT_STATE_VERSION,
    .load_roms           = vigilant_load_roms,
    .reset               = vigilant_reset,
    .apply_config        = vigilant_apply_config,
    .set_inputs          = vigilant_set_inputs,
    .on_vblank           = vigilant_on_vblank,
    .audio_open          = vigilant_audio_open,
    .audio_close         = vigilant_audio_close,
    .audio_set_muted     = vigilant_audio_set_muted,
    .audio_is_muted      = vigilant_audio_is_muted,
    .audio_clear_buffers = vigilant_audio_clear_buffers,
    .audio_catchup       = vigilant_audio_catchup,
    .audio_submit        = vigilant_audio_submit,
    .audio_set_speed     = vigilant_audio_set_speed,
    .render_frame        = vigilant_render_frame,
    .get_framebuffer     = vigilant_get_framebuffer,
    .save_ppm            = vigilant_save_ppm,
    .state_size          = vigilant_state_size,
    .save_state          = vigilant_save_state,
    .load_state          = vigilant_load_state,
    .print_test_stats    = vigilant_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "Punch",
    .btn2_label          = "Kick",
    .has_difficulty      = 1,
    .has_overclock       = 0,
};

const GameDriver *game_get_driver(void) {
    return &g_vigilant_driver;
}

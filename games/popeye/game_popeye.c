#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Popeye (TPP2) timing from MAME popeye.cpp:542-555:
 *   Main Z80 = 8.0 MHz / 2 = 4,000,000 Hz
 *   Screen   = 59.94 Hz -> 66,733 Z80 cycles/frame
 */
#define POPEYE_CPU_HZ           4000000.0
#define POPEYE_TARGET_HZ        59.94
#define POPEYE_CYCLES_PER_FRAME ((uint64_t)(POPEYE_CPU_HZ / POPEYE_TARGET_HZ))
#define POPEYE_STATE_MAGIC      0x50504F50u /* "POPP" little-endian */
#define POPEYE_STATE_VERSION    1u

typedef struct {
    uint8_t         ram_8800[0x0800]; /* low RAM + DMA source + high RAM */
    uint8_t         vram_a000[0x0800]; /* videoram + colorram */
    PopeyeHW        hw;
    PopeyeAudioSave audio;
} PopeyeStateBlob;

static uint8_t     g_main_rom[0x8000];
static PopeyeHW    g_hw;
static PopeyeVideo g_video;
static PopeyeAudio g_audio;
static Z80CPU     *g_last_cpu = NULL;

static uint8_t popeye_dsw0_from_cfg(const DkongConfig *cfg) {
    /* DSW0 (popeye.cpp:417-436):
     *   bits 0-3: Coinage (0x0F=1C/1C, 0x0D=2C/1C, 0x0E=1C/2C, 0x0A=3C/1C,
     *                      0x03=1C/3C, 0x09=4C/1C, 0x05=5C/1C, 0x08=6C/1C, 0x00=Free Play)
     *   bit 4   : Unused (active-low -> 1)
     *   bits 5-6: Copyright (0x40 = Nintendo)
     *   bit 7   : Driven dynamically by DSW1 mux
     */
    if (!cfg) return 0x5Fu;
    uint8_t coin = 0x0Fu;
    switch (cfg->coinage) {
        case 0:  coin = 0x0Fu; break; /* 1C/1C */
        case 1:  coin = 0x0Du; break; /* 2C/1C */
        case 2:  coin = 0x0Eu; break; /* 1C/2C */
        case 3:  coin = 0x0Au; break; /* 3C/1C */
        case 4:  coin = 0x03u; break; /* 1C/3C */
        case 5:  coin = 0x09u; break; /* 4C/1C */
        case 6:  coin = 0x05u; break; /* 5C/1C */
        case 7:  coin = 0x00u; break; /* Free Play */
        default: coin = 0x0Fu; break;
    }
    return (uint8_t)(0x50u | coin);
}

static uint8_t popeye_dsw1_from_cfg(const DkongConfig *cfg) {
    /* DSW1 (popeye.cpp:438-458):
     *   bits 0-1: Lives (0x03=1, 0x02=2, 0x01=3, 0x00=4)
     *   bits 2-3: Difficulty (0x0C=Easy, 0x08=Medium, 0x04=Hard, 0x00=Hardest)
     *   bits 4-5: Bonus (0x30=40000, 0x20=60000, 0x10=80000, 0x00=None)
     *   bit 6   : Demo Sounds (0x00=On, 0x40=Off)
     *   bit 7   : Cabinet (0x00=Upright, 0x80=Cocktail)
     */
    if (!cfg) return 0x3Du;
    uint8_t v = 0u;
    switch (cfg->lives) {
        case 1:  v |= 0x03u; break;
        case 2:  v |= 0x02u; break;
        case 3:  v |= 0x01u; break;
        case 4:
        case 5:
        case 6:  v |= 0x00u; break;
        default: v |= 0x01u; break;
    }
    switch (cfg->difficulty) {
        case 0:  v |= 0x0Cu; break; /* Easy */
        case 1:  v |= 0x08u; break; /* Medium */
        case 2:  v |= 0x04u; break; /* Hard */
        case 3:  v |= 0x00u; break; /* Hardest */
        default: v |= 0x0Cu; break;
    }
    switch (cfg->bonus) {
        case 0:  v |= 0x30u; break; /* 40000 */
        case 1:  v |= 0x20u; break; /* 60000 */
        case 2:  v |= 0x10u; break; /* 80000 */
        case 3:  v |= 0x00u; break; /* None */
        default: v |= 0x30u; break;
    }
    if (cfg->cabinet == 0) v |= 0x80u; /* Cocktail */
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

static int popeye_load_roms(const char *rom_dir) {
    uint8_t raw[0x8000];
    if (!load_rom_exact(rom_dir, "tpp2-c.7a", raw + 0x0000, 0x2000)) return 0;
    if (!load_rom_exact(rom_dir, "tpp2-c.7b", raw + 0x2000, 0x2000)) return 0;
    if (!load_rom_exact(rom_dir, "tpp2-c.7c", raw + 0x4000, 0x2000)) return 0;
    if (!load_rom_exact(rom_dir, "tpp2-c.7e", raw + 0x6000, 0x2000)) return 0;
    popeye_decrypt_rom(raw, g_main_rom, sizeof(g_main_rom));

    if (!popeye_video_load_roms(&g_video, rom_dir)) return 0;

    popeye_audio_init(&g_audio);
    popeye_audio_bind(&g_audio);
    return 1;
}

static void popeye_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_main_rom, sizeof(g_main_rom));
    z80_reset(cpu);

    popeye_hw_init(&g_hw);
    g_hw.dsw0 = popeye_dsw0_from_cfg(cfg);
    g_hw.dsw1 = popeye_dsw1_from_cfg(cfg);
    popeye_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    popeye_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void popeye_apply_config(const DkongConfig *cfg) {
    g_hw.dsw0 = popeye_dsw0_from_cfg(cfg);
    g_hw.dsw1 = popeye_dsw1_from_cfg(cfg);
}

static void popeye_set_inputs(const GameInputs *in) {
    /* Active-high inputs matching MAME popeye.cpp:373-415 */
    uint8_t p1  = 0x00u;
    uint8_t sys = 0x00u;

    if (in) {
        if (in->right)  p1 |= 0x01u;
        if (in->left)   p1 |= 0x02u;
        if (in->up)     p1 |= 0x04u;
        if (in->down)   p1 |= 0x08u;
        if (in->jump)   p1 |= 0x10u; /* Button 1: Punch */

        if (in->start1) sys |= 0x04u;
        if (in->start2) sys |= 0x08u;

        if (in->coin && !g_hw.coin_prev) {
            g_hw.coin_pulse = 3u;
        }
        g_hw.coin_prev = in->coin ? 1u : 0u;
        if (g_hw.coin_pulse > 0u) {
            sys |= 0x80u; /* Coin 1 */
            g_hw.coin_pulse--;
        }
    }

    g_hw.p1  = p1;
    g_hw.p2  = 0x00u;
    g_hw.sys = sys;
}

static void popeye_on_vblank(Z80CPU *cpu) {
    /* DMA source copy: 0x8C00..0x8E7F (640 bytes) -> sprite_ram, scroll, palette bank */
    memcpy(g_hw.sprite_ram, &cpu->mem[0x8C00], sizeof(g_hw.sprite_ram));
    g_hw.background_scroll[0] = cpu->mem[0x8C00];
    g_hw.background_scroll[1] = cpu->mem[0x8C01];
    g_hw.background_scroll[2] = cpu->mem[0x8C02];
    g_hw.palette_bank         = cpu->mem[0x8C03];

    g_hw.field ^= 1u;
    g_hw.vblanks++;

    /* NMI is gated by Z80 I register bit 0 (tnx1_state::refresh_w, popeye.cpp:86-97) */
    if ((cpu->i & 0x01u) != 0u) {
        cpu->nmi_pending = 1u;
        g_hw.nmis++;
    }
}

static void popeye_render_frame(const Z80CPU *cpu) {
    popeye_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *popeye_get_framebuffer(void) {
    return g_video.fb;
}

static int popeye_save_ppm(const char *path) {
    return popeye_video_save_ppm(&g_video, path);
}

static size_t popeye_state_size(void) {
    return sizeof(PopeyeStateBlob);
}

static int popeye_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(PopeyeStateBlob)) {
        return 0;
    }
    PopeyeStateBlob *st = (PopeyeStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram_8800, &g_last_cpu->mem[0x8800], sizeof(st->ram_8800));
    memcpy(st->vram_a000, &g_last_cpu->mem[0xA000], sizeof(st->vram_a000));
    st->hw = g_hw;
    st->hw.audio = NULL;
    popeye_audio_save(&g_audio, &st->audio);
    return 1;
}

static int popeye_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                             const void *src, size_t size) {
    if (size != sizeof(PopeyeStateBlob)) {
        return 0;
    }
    const PopeyeStateBlob *st = (const PopeyeStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_main_rom, sizeof(g_main_rom));
    memcpy(&cpu->mem[0x8800], st->ram_8800, sizeof(st->ram_8800));
    memcpy(&cpu->mem[0xA000], st->vram_a000, sizeof(st->vram_a000));

    g_hw = st->hw;
    g_hw.dsw0 = popeye_dsw0_from_cfg(cfg);
    g_hw.dsw1 = popeye_dsw1_from_cfg(cfg);
    g_hw.p1   = 0x00u;
    g_hw.p2   = 0x00u;
    g_hw.sys  = 0x00u;
    g_hw.coin_prev  = 0u;
    g_hw.coin_pulse = 0u;
    g_hw.audio = &g_audio;

    popeye_hw_attach(cpu, &g_hw);
    /* Restore audio with bound port callbacks after g_hw is populated */
    popeye_audio_restore(&g_audio, &st->audio, NULL, NULL, NULL);
    popeye_hw_attach_ay_ports(&g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void popeye_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("vbl=%llu nmi=%llu ram_exec=%llu | ay_awr=%llu ay_dwr=%llu ay_rd=%llu samples=%llu peak=%d",
           (unsigned long long)g_hw.vblanks,
           (unsigned long long)g_hw.nmis,
           (unsigned long long)g_hw.ram_exec_hits,
           (unsigned long long)g_audio.ay_addr_wr,
           (unsigned long long)g_audio.ay_data_wr,
           (unsigned long long)g_audio.ay_data_rd,
           (unsigned long long)g_audio.samples_generated,
           (int)g_audio.peak_sample);
}

static const GameDriver g_popeye_driver = {
    .id                  = "popeye",
    .title               = "Popeye (revision D, Nintendo 1982)",
    .default_cfg         = "games/popeye/popeye.cfg",
    .default_rom_dir     = "rom/popeye",
    .default_missing     = "faltantes_popeye.txt",
    .default_quicksave   = "quicksave_popeye.bin",
    .default_shot        = "screenshot_popeye.ppm",
    .fb_w                = POPEYE_FB_W,
    .fb_h                = POPEYE_FB_H,
    .target_hz           = POPEYE_TARGET_HZ,
    .cycles_per_frame    = POPEYE_CYCLES_PER_FRAME,
    .state_magic         = POPEYE_STATE_MAGIC,
    .state_version       = POPEYE_STATE_VERSION,
    .load_roms           = popeye_load_roms,
    .reset               = popeye_reset,
    .apply_config        = popeye_apply_config,
    .set_inputs          = popeye_set_inputs,
    .on_vblank           = popeye_on_vblank,
    .audio_open          = popeye_audio_open,
    .audio_close         = popeye_audio_close,
    .audio_set_muted     = popeye_audio_set_muted,
    .audio_is_muted      = popeye_audio_is_muted,
    .audio_clear_buffers = popeye_audio_clear_buffers,
    .audio_catchup       = popeye_audio_catchup,
    .audio_submit        = popeye_audio_submit,
    .audio_set_speed     = popeye_audio_set_speed,
    .render_frame        = popeye_render_frame,
    .get_framebuffer     = popeye_get_framebuffer,
    .save_ppm            = popeye_save_ppm,
    .state_size          = popeye_state_size,
    .save_state          = popeye_save_state,
    .load_state          = popeye_load_state,
    .print_test_stats    = popeye_print_test_stats,
    .num_buttons         = 1,
    .btn1_label          = "Punch",
    .has_difficulty      = 1,
    .has_overclock       = 0,
};

const GameDriver *game_get_driver(void) {
    return &g_popeye_driver;
}

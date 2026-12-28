#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Shoot Out (US, Data East DE-0219, 1985) timing from MAME shootout.cpp:
 *   XTAL = 12 MHz, Main DECO 222 (MOS 6502) = 2.000 MHz (XTAL/6)
 *   Pixel clock = 6 MHz (XTAL/2), HTOTAL = 384, VTOTAL = 262 -> 59.637405 Hz
 *   33,536 cycles per frame (262 lines x 128 cycles/line)
 */
#define SHOOTOUT_CYCLES_PER_FRAME 33536u
#define SHOOTOUT_TARGET_HZ        (12000000.0 / (2.0 * 384.0 * 262.0))

#define SHOOTOUT_STATE_MAGIC   0x54534F53u /* "SOST" little-endian */
#define SHOOTOUT_STATE_VERSION 1u

typedef struct {
    uint8_t           ram[0x3000]; /* 0x0000..0x2FFF: work, sprite, text & video RAM */
    ShootoutHW        hw;
    ShootoutAudioSave audio;
} ShootoutStateBlob;

static uint8_t       g_fixed_rom[0x8000]; /* cu00.b1 (32 KB, unencrypted data) */
static uint8_t       g_banks[0xC000];     /* 3 x 16 KB (cu02.c3 + cu01.c1) */
static ShootoutHW    g_hw;
static ShootoutVideo g_video;
static ShootoutAudio g_audio;
static M6502CPU     *g_last_cpu = NULL;

static uint8_t shootout_dsw1_from_cfg(const DkongConfig *cfg) {
    /* MAME shootout.cpp:410-430 DSW1 (active-LOW except cabinet/freeze):
     *   bits 0-1: Coin A (0x03=1C/1C, 0x00=2C/1C, 0x02=1C/2C, 0x01=1C/3C)
     *   bits 2-3: Coin B (same shifted <<2)
     *   bit 4:    Unused (0x10)
     *   bit 5:    Demo Sounds (0x20=On, 0x00=Off)
     *   bit 6:    Cabinet (0x00=Upright, 0x40=Cocktail)
     *   bit 7:    Freeze (0x80=Off)
     */
    uint8_t c = 0x03u;
    if (cfg) {
        switch (cfg->coinage) {
            case 0: c = 0x03u; break; /* 1C_1C */
            case 1: c = 0x00u; break; /* 2C_1C */
            case 5: c = 0x02u; break; /* 1C_2C */
            case 6: c = 0x01u; break; /* 1C_3C */
            default: c = 0x03u; break;
        }
    }
    uint8_t v = (uint8_t)(0xB0u | c | (c << 2)); /* Unused=1, Demo Sounds=On, Freeze=Off */
    if (cfg && !cfg->cabinet) v |= 0x40u; /* 0=Upright, 0x40=Cocktail */
    return v;
}

static uint8_t shootout_dsw2_from_cfg(const DkongConfig *cfg) {
    /* MAME shootout.cpp:432-450 DSW2 (bits 0..5):
     *   bits 0-1: Lives (0x01=1, 0x03=3, 0x02=5, 0x00=Infinite)
     *   bits 2-3: Bonus Life (0x0C=20k/70k, 0x08=30k/80k, 0x04=40k/90k, 0x00=70k)
     *   bits 4-5: Difficulty (0x30=Easy, 0x20=Normal, 0x10=Hard, 0x00=Very Hard)
     */
    if (!cfg) {
        return 0x3Fu;
    }
    uint8_t v = 0x00u;
    switch (cfg->lives) {
        case 1:  v |= 0x01u; break;
        case 3:  v |= 0x03u; break;
        case 5:  v |= 0x02u; break;
        case 6:  v |= 0x00u; break; /* Infinite */
        default: v |= 0x03u; break;
    }
    if (cfg->bonus <= 7000)       v |= 0x0Cu; /* 20k/70k */
    else if (cfg->bonus <= 10000) v |= 0x08u; /* 30k/80k */
    else if (cfg->bonus <= 15000) v |= 0x04u; /* 40k/90k */
    else                          v |= 0x00u; /* 70k */

    switch (cfg->difficulty) {
        case 0:  v |= 0x30u; break; /* Easy */
        case 1:  v |= 0x20u; break; /* Normal */
        case 2:  v |= 0x10u; break; /* Hard */
        default: v |= 0x00u; break; /* Very Hard */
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

static int shootout_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "cu00.b1", g_fixed_rom, 0x8000u)) return 0;
    if (!load_rom_exact(rom_dir, "cu02.c3", &g_banks[0x0000u], 0x8000u)) return 0;
    if (!load_rom_exact(rom_dir, "cu01.c1", &g_banks[0x8000u], 0x4000u)) return 0;

    if (!shootout_video_load_roms(&g_video, rom_dir)) return 0;
    if (!shootout_audio_load_roms(&g_audio, rom_dir)) return 0;

    shootout_audio_bind(&g_audio);
    return 1;
}

static void shootout_apply_config(const DkongConfig *cfg) {
    g_hw.dsw1 = shootout_dsw1_from_cfg(cfg);
    g_hw.dsw2 = shootout_dsw2_from_cfg(cfg);
}

static void shootout_reset_m6502(M6502CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x8000u], g_fixed_rom, sizeof(g_fixed_rom));
    cpu->decimal_disabled = 0u; /* Real MOS 6502 / DECO 222: BCD active */

    shootout_hw_init(&g_hw);
    g_hw.banks = g_banks;
    shootout_hw_apply_bank(cpu, &g_hw, 0u);
    shootout_apply_config(cfg);

    shootout_audio_bind(&g_audio);
    shootout_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    shootout_hw_attach(cpu, &g_hw);
    m6502_reset(cpu);
    cpu->missing_path = missing_path;
}

static void shootout_set_inputs(const GameInputs *in) {
    /* MAME shootout.cpp:388-408 (P1 active-LOW, P2 COIN1/2 active-HIGH):
     *   P1: 0x01=Right, 0x02=Left, 0x04=Up, 0x08=Down, 0x10=Btn1(Shoot), 0x20=Btn2(Dodge), 0x40=S1, 0x80=S2
     *   P2: bits 0..5 = 0x3F (active-LOW released), bit 7 = COIN1 (active-HIGH + NMI)
     */
    uint8_t p1 = 0xFFu;
    if (in->right)   p1 &= (uint8_t)~0x01u;
    if (in->left)    p1 &= (uint8_t)~0x02u;
    if (in->up)      p1 &= (uint8_t)~0x04u;
    if (in->down)    p1 &= (uint8_t)~0x08u;
    if (in->jump)    p1 &= (uint8_t)~0x10u; /* Button 1: Shoot */
    if (in->button2) p1 &= (uint8_t)~0x20u; /* Button 2: Dodge */
    if (in->start1)  p1 &= (uint8_t)~0x40u;
    if (in->start2)  p1 &= (uint8_t)~0x80u;

    uint8_t p2 = 0x3Fu;
    if (in->coin) p2 |= 0x80u;

    g_hw.p1 = p1;
    g_hw.p2 = p2;
    if (g_last_cpu) {
        shootout_hw_update_coin_nmi(g_last_cpu, &g_hw, in->coin ? 1 : 0);
    }
}

static void shootout_run_frame_m6502(M6502CPU *cpu, uint64_t target_cycles) {
    shootout_hw_run_frame(cpu, &g_hw, target_cycles);
}

static void shootout_on_vblank_m6502(M6502CPU *cpu) {
    (void)cpu; /* VBlank flag polling is handled inside shootout_hw_run_frame */
}

static void shootout_render_frame_m6502(const M6502CPU *cpu) {
    shootout_video_render(&g_video, cpu, (int)g_hw.flip_screen, g_hw.frame_num);
}

static const uint32_t *shootout_get_framebuffer(void) {
    return g_video.fb;
}

static int shootout_save_ppm(const char *path) {
    return shootout_video_save_ppm(&g_video, path);
}

static size_t shootout_state_size(void) {
    return sizeof(ShootoutStateBlob);
}

static int shootout_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(ShootoutStateBlob)) {
        return 0;
    }
    ShootoutStateBlob *st = (ShootoutStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, &g_last_cpu->mem[0x0000u], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.banks = NULL;
    st->hw.audio = NULL;
    shootout_audio_save(&g_audio, &st->audio);
    return 1;
}

static int shootout_load_state_m6502(M6502CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                                     const void *src, size_t size) {
    if (size != sizeof(ShootoutStateBlob)) {
        return 0;
    }
    const ShootoutStateBlob *st = (const ShootoutStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0000u], st->ram, sizeof(st->ram));
    memcpy(&cpu->mem[0x8000u], g_fixed_rom, sizeof(g_fixed_rom));
    cpu->decimal_disabled = 0u;

    g_hw = st->hw;
    g_hw.banks = g_banks;
    shootout_hw_apply_bank(cpu, &g_hw, g_hw.cur_bank);
    shootout_apply_config(cfg);
    g_hw.p1 = 0xFFu;
    g_hw.p2 = 0x3Fu;
    g_hw.coin_line = 0u;

    shootout_audio_bind(&g_audio);
    shootout_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    shootout_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void shootout_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("bk=%llu snd_cmd=%llu vb_poll=%llu | snd_irq=%llu snd_nmi=%llu ym_wr=%llu snd_miss=%llu peak=%d",
           (unsigned long long)g_hw.bank_switches,
           (unsigned long long)g_hw.snd_cmds,
           (unsigned long long)g_hw.vblank_polls,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.snd_nmis,
           (unsigned long long)g_audio.ym.reg_writes,
           (unsigned long long)g_audio.snd_missing,
           (int)g_audio.peak_sample);
}

static const GameDriver g_shootout_driver = {
    .id                  = "shootout",
    .title               = "Shoot Out (US)",
    .default_cfg         = "games/shootout/shootout.cfg",
    .default_rom_dir     = "rom/shootout",
    .default_missing     = "faltantes_shootout.txt",
    .default_quicksave   = "quicksave_shootout.bin",
    .default_shot        = "screenshot_shootout.ppm",
    .fb_w                = SHOOTOUT_FB_W,
    .fb_h                = SHOOTOUT_FB_H,
    .target_hz           = SHOOTOUT_TARGET_HZ,
    .cycles_per_frame    = SHOOTOUT_CYCLES_PER_FRAME,
    .state_magic         = SHOOTOUT_STATE_MAGIC,
    .state_version       = SHOOTOUT_STATE_VERSION,
    .num_buttons         = 2,
    .btn1_label          = "Shoot",
    .btn2_label          = "Dodge",
    .has_difficulty      = 1,
    .load_roms           = shootout_load_roms,
    .apply_config        = shootout_apply_config,
    .set_inputs          = shootout_set_inputs,
    .audio_open          = shootout_audio_open,
    .audio_close         = shootout_audio_close,
    .audio_set_muted     = shootout_audio_set_muted,
    .audio_is_muted      = shootout_audio_is_muted,
    .audio_clear_buffers = shootout_audio_clear_buffers,
    .audio_catchup       = shootout_audio_catchup,
    .audio_submit        = shootout_audio_submit,
    .audio_set_speed     = shootout_audio_set_speed,
    .get_framebuffer     = shootout_get_framebuffer,
    .save_ppm            = shootout_save_ppm,
    .state_size          = shootout_state_size,
    .save_state          = shootout_save_state,
    .print_test_stats    = shootout_print_test_stats,
    .reset_m6502         = shootout_reset_m6502,
    .run_frame_m6502     = shootout_run_frame_m6502,
    .on_vblank_m6502     = shootout_on_vblank_m6502,
    .render_frame_m6502  = shootout_render_frame_m6502,
    .load_state_m6502    = shootout_load_state_m6502,
};

const GameDriver *game_get_driver(void) {
    return &g_shootout_driver;
}

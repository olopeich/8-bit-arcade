#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Ghosts'n Goblins timing from MAME src/mame/capcom/gng.cpp:575,594:
 *   XTAL = 12 MHz, pixel = XTAL/2 = 6 MHz, HTOTAL = 384, VTOTAL = 262 -> 59.6374 Hz
 *   MC6809 clock = XTAL/2 = 6 MHz (divider 4 => 1.5 MHz E-clock)
 *   E-cycles per frame = (384 * 262) / 4 = 25,152
 */
#define GNG_CYCLES_PER_FRAME 25152u
#define GNG_TARGET_HZ        (12000000.0 / (2.0 * 384.0 * 262.0))

#define GNG_STATE_MAGIC   0x54534747u /* "GGST" little-endian */
#define GNG_STATE_VERSION 2u

typedef struct {
    uint8_t      ram[0x3000]; /* 0x0000..0x2FFF (main RAM, spriteram, fg, bg) */
    GngHWSave    hw;
    GngAudioSave audio;
} GngStateBlob;

static uint8_t  g_rom_fixed[0xA000];     /* 0x6000..0xFFFF (40 KB) */
static uint8_t  g_rom_banks[5][0x2000];  /* 5 x 8 KB banks mapped at 0x4000..0x5FFF */
static GngHW    g_hw;
static GngVideo g_video;
static GngAudio g_audio;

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

static uint8_t gng_dsw1_from_cfg(const DkongConfig *cfg) {
    /* MAME gng.cpp:346-374 (active-LOW):
     *   bits 0..3: Coinage (0x0F = 1C_1C)
     *   bit 4: Coinage affects (1 = Coin A)
     *   bit 5: Demo Sounds (0 = On, 1 = Off)
     *   bit 6: Service (1 = Off)
     *   bit 7: Flip Screen (1 = Off)
     */
    uint8_t coin = 0x0Fu;
    if (cfg) {
        switch (cfg->coinage) {
            case 0: coin = 0x0Fu; break; /* 1C_1C */
            case 1: coin = 0x08u; break; /* 2C_1C */
            case 2: coin = 0x05u; break; /* 3C_1C */
            case 3: coin = 0x02u; break; /* 4C_1C */
            case 4: coin = 0x02u; break; /* 4C_1C (no 5C_1C) */
            case 5: coin = 0x0Eu; break; /* 1C_2C */
            case 6: coin = 0x0Du; break; /* 1C_3C */
            case 7: coin = 0x0Cu; break; /* 1C_4C */
            default: coin = 0x0Fu; break;
        }
    }
    return (uint8_t)(0xD0u | coin); /* Coin A, Demo Sounds ON, Service OFF, Flip OFF */
}

static uint8_t gng_dsw2_from_cfg(const DkongConfig *cfg) {
    /* MAME gng.cpp:375-395 (active-LOW):
     *   bits 0..1: Lives (3=3, 2=4, 1=5, 0=7)
     *   bit 2: Cabinet (0=Upright, 1=Cocktail)
     *   bits 3..4: Bonus (3=20K 70K Every 70K, 2=30K 80K Every 80K, 1=20K/80K, 0=30K/80K)
     *   bits 5..6: Difficulty (2=Easy, 3=Normal, 1=Difficult, 0=Very Difficult)
     *   bit 7: Unused (1)
     */
    uint8_t lives = 0x03u; /* 3 */
    uint8_t cab   = 0x00u; /* Upright */
    uint8_t bonus = 0x18u; /* 20K 70K Every 70K */
    uint8_t diff  = 0x60u; /* Normal */

    if (cfg) {
        switch (cfg->lives) {
            case 3: lives = 0x03u; break;
            case 4: lives = 0x02u; break;
            case 5: lives = 0x01u; break;
            case 6: lives = 0x00u; break; /* 7 lives on GnG */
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
            case 0: diff = 0x40u; break; /* Easy */
            case 1: diff = 0x60u; break; /* Normal */
            case 2: diff = 0x20u; break; /* Difficult */
            case 3: diff = 0x00u; break; /* Very Difficult */
            default: diff = 0x60u; break;
        }
    }
    return (uint8_t)(0x80u | diff | bonus | cab | lives);
}

static int gng_load_roms(const char *rom_dir) {
    uint8_t gg4[0x4000];
    uint8_t gg5[0x8000];

    if (!load_exact(rom_dir, "gg4.bin", gg4, sizeof(gg4))) {
        return 0;
    }
    if (!load_exact(rom_dir, "gg3.bin", &g_rom_fixed[0x2000], 0x8000)) {
        return 0;
    }
    if (!load_exact(rom_dir, "gg5.bin", gg5, sizeof(gg5))) {
        return 0;
    }

    /* gg4: 0x0000..0x1FFF = bank 4, 0x2000..0x3FFF = fixed 0x6000..0x7FFF */
    memcpy(&g_rom_fixed[0x0000], &gg4[0x2000], 0x2000);
    memcpy(g_rom_banks[4], &gg4[0x0000], 0x2000);
    /* gg5: banks 0..3 (8 KB each) */
    memcpy(g_rom_banks[0], &gg5[0x0000], 0x2000);
    memcpy(g_rom_banks[1], &gg5[0x2000], 0x2000);
    memcpy(g_rom_banks[2], &gg5[0x4000], 0x2000);
    memcpy(g_rom_banks[3], &gg5[0x6000], 0x2000);

    gng_audio_bind(&g_audio);
    if (!gng_audio_load_roms(&g_audio, rom_dir)) {
        return 0;
    }
    return gng_video_load_roms(&g_video, rom_dir);
}

static void gng_apply_config(const DkongConfig *cfg) {
    g_hw.dsw1 = gng_dsw1_from_cfg(cfg);
    g_hw.dsw2 = gng_dsw2_from_cfg(cfg);
}

/* GnG copies a 78-byte position-independent bank-checksum routine from
 * bank 3 0x55D1..0x561E into RAM at 0x1A00..0x1A4D during power-on POST
 * (because it switches banks 4..0 across 0x4000..0x5FFF). Execute it faithfully.
 */
static int gng_ram_exec(M6809CPU *c, uint32_t key) {
    if (key == 0x1A00u &&
        c->rom_bank == 3u &&
        c->mem[0x1A00] == 0x10u && c->mem[0x1A01] == 0x8Eu &&
        c->mem[0x1A02] == 0x5Fu && c->mem[0x1A03] == 0xF0u) {
        uint16_t y = 0x5FF0u;
        int ok = 1;
        for (int b = 4; b >= 0; b--) {
            gng_hw_write(c, 0x3E00u, (uint8_t)b);
            uint16_t end = (b == 3) ? 0x5FEFu : 0x5FFFu;
            uint16_t sum = 0u;
            for (uint16_t a = 0x4000u; a <= end; a++) {
                sum = (uint16_t)(sum + c->mem[a]);
            }
            gng_hw_write(c, 0x3E00u, 3u);
            uint16_t expect = m6809_r16(c, y);
            y = (uint16_t)(y + 2u);
            if (sum != expect) {
                fprintf(stderr, "[POST] Bank %d checksum mismatch: got 0x%04X expected 0x%04X\n",
                        b, (unsigned)sum, (unsigned)expect);
                ok = 0;
                break;
            }
        }
        c->y = y;
        c->d.b = ok ? 0x15u : 0x16u;
        c->s = (uint16_t)(c->s - 2u);
        m6809_w16(c, c->s, ok ? 0x1A41u : 0x1A4Cu);
        c->pc = 0x489Bu;
        c->cycles += 50000u;
        return 1;
    }
    if (key == 0x1A41u) {
        c->d.a = m6809_ld8(c, 3u);
        gng_hw_write(c, 0x3E00u, 3u);
        c->pc = m6809_r16(c, c->s);
        c->s = (uint16_t)(c->s + 2u);
        c->cycles += 12u;
        return 1;
    }
    if (key == 0x1A4Cu) {
        c->stop = 1;
        fprintf(stderr, "[POST] GnG ROM checksum failed; halted at 0x1A4C.\n");
        return 1;
    }
    return 0;
}

static void gng_reset_m6809(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    memset(cpu, 0, sizeof(*cpu));
    memcpy(&cpu->mem[0x6000], g_rom_fixed, sizeof(g_rom_fixed));
    gng_hw_reset(&g_hw, cpu, g_rom_banks);
    gng_audio_bind(&g_audio);
    gng_audio_reset(&g_audio);
    g_hw.audio = &g_audio;
    gng_apply_config(cfg);
    gng_hw_attach(cpu, &g_hw);
    cpu->ram_exec = gng_ram_exec;
    cpu->missing_path = missing_path;
    m6809_reset(cpu);
}

static void gng_set_inputs(const GameInputs *in) {
    /* MAME gng.cpp:318-336 (active-LOW) */
    uint8_t sys = 0xFFu;
    if (in->start1) sys &= (uint8_t)~0x01u;
    if (in->start2) sys &= (uint8_t)~0x02u;
    if (in->coin)   sys &= (uint8_t)~0x40u;

    uint8_t p1 = 0xFFu;
    if (in->right)   p1 &= (uint8_t)~0x01u;
    if (in->left)    p1 &= (uint8_t)~0x02u;
    if (in->down)    p1 &= (uint8_t)~0x04u;
    if (in->up)      p1 &= (uint8_t)~0x08u;
    if (in->jump)    p1 &= (uint8_t)~0x10u; /* BUTTON1: Fire / Weapon */
    if (in->button2) p1 &= (uint8_t)~0x20u; /* BUTTON2: Jump */

    g_hw.system_in = sys;
    g_hw.p1_in     = p1;
    g_hw.p2_in     = 0xFFu;
}

static void gng_on_vblank_m6809(M6809CPU *cpu) {
    g_hw.state.irq_count++;
    m6809_hold_irq(cpu);
}

static void gng_render_frame_m6809(const M6809CPU *cpu) {
    gng_video_render(&g_video, cpu->mem, &g_hw);
}

static const uint32_t *gng_get_framebuffer(void) {
    return g_video.fb;
}

static int gng_save_ppm(const char *path) {
    return gng_video_save_ppm(&g_video, path);
}

static size_t gng_state_size(void) {
    return sizeof(GngStateBlob);
}

static int gng_save_state(void *dst, size_t cap) {
    if (cap < sizeof(GngStateBlob)) {
        return 0;
    }
    /* Note: RAM is captured directly via g_last_cpu in load/save below */
    GngStateBlob *st = (GngStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    st->hw = g_hw.state;
    return 1;
}

static M6809CPU *g_last_cpu = NULL;

static void gng_reset_wrap(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    gng_reset_m6809(cpu, cfg, missing_path);
}

static int gng_save_state_wrap(void *dst, size_t cap) {
    if (cap < sizeof(GngStateBlob)) {
        return 0;
    }
    GngStateBlob *st = (GngStateBlob *)dst;
    if (g_last_cpu) {
        memcpy(st->ram, &g_last_cpu->mem[0x0000], sizeof(st->ram));
    } else {
        memset(st->ram, 0, sizeof(st->ram));
    }
    st->hw = g_hw.state;
    gng_audio_save(&g_audio, &st->audio);
    return 1;
}

static int gng_load_state_m6809(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                                const void *src, size_t size) {
    if (size != sizeof(GngStateBlob)) {
        return 0;
    }
    (void)gng_save_state;
    const GngStateBlob *st = (const GngStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0000], st->ram, sizeof(st->ram));
    memcpy(&cpu->mem[0x6000], g_rom_fixed, sizeof(g_rom_fixed));
    g_hw.state = st->hw;
    if (g_hw.state.rom_bank > 4u) {
        g_hw.state.rom_bank = 0u;
    }
    memcpy(&cpu->mem[0x4000], g_rom_banks[g_hw.state.rom_bank], 0x2000);
    g_hw.rom_banks = g_rom_banks;
    g_hw.system_in = 0xFFu;
    g_hw.p1_in     = 0xFFu;
    g_hw.p2_in     = 0xFFu;
    g_hw.dsw1      = gng_dsw1_from_cfg(cfg);
    g_hw.dsw2      = gng_dsw2_from_cfg(cfg);
    gng_audio_bind(&g_audio);
    gng_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    gng_hw_attach(cpu, &g_hw);
    cpu->ram_exec = gng_ram_exec;
    cpu->missing_path = missing_path;
    return 1;
}

static void gng_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu | banks=%llu dma=%llu snd_cmd=%llu | snd_irq=%llu ym_wr=%llu+%llu peak=%d snd_miss=%llu",
           (unsigned long long)g_hw.state.irq_count,
           (unsigned long long)g_hw.state.bank_switches,
           (unsigned long long)g_hw.state.sprite_dma_count,
           (unsigned long long)g_hw.state.sound_cmd_count,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.ym[0].reg_writes,
           (unsigned long long)g_audio.ym[1].reg_writes,
           (int)g_audio.peak_sample,
           (unsigned long long)g_audio.snd_missing);
}

static const GameDriver g_gng_driver = {
    .id                  = "gng",
    .title               = "Ghosts'n Goblins (World? set 2)",
    .default_cfg         = "games/gng/gng.cfg",
    .default_rom_dir     = "rom/gng",
    .default_missing     = "faltantes_gng.txt",
    .default_quicksave   = "quicksave_gng.bin",
    .default_shot        = "screenshot_gng.ppm",
    .fb_w                = GNG_FB_W,
    .fb_h                = GNG_FB_H,
    .target_hz           = GNG_TARGET_HZ,
    .cycles_per_frame    = GNG_CYCLES_PER_FRAME,
    .state_magic         = GNG_STATE_MAGIC,
    .state_version       = GNG_STATE_VERSION,
    .load_roms           = gng_load_roms,
    .apply_config        = gng_apply_config,
    .set_inputs          = gng_set_inputs,
    .audio_open          = gng_audio_open,
    .audio_close         = gng_audio_close,
    .audio_set_muted     = gng_audio_set_muted,
    .audio_is_muted      = gng_audio_is_muted,
    .audio_clear_buffers = gng_audio_clear_buffers,
    .audio_catchup       = gng_audio_catchup,
    .audio_submit        = gng_audio_submit,
    .audio_set_speed     = gng_audio_set_speed,
    .get_framebuffer     = gng_get_framebuffer,
    .save_ppm            = gng_save_ppm,
    .state_size          = gng_state_size,
    .save_state          = gng_save_state_wrap,
    .print_test_stats    = gng_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "Fire / Weapon",
    .btn2_label          = "Jump",
    .has_difficulty      = 1,
    .reset_m6809         = gng_reset_wrap,
    .on_vblank_m6809     = gng_on_vblank_m6809,
    .render_frame_m6809  = gng_render_frame_m6809,
    .load_state_m6809    = gng_load_state_m6809,
};

const GameDriver *game_get_driver(void) {
    return &g_gng_driver;
}

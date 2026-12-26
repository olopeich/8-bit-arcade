#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Exact Pengo timing from MAME src/mame/pacman/pengo.cpp:58-61:
 *   XTAL = 18.432 MHz, Z80 = XTAL/6 = 3.072 MHz
 *   PIXEL = XTAL/3 = 6.144 MHz, HTOTAL = 384, VTOTAL = 264 -> 60.6060606 Hz
 *   50,688 Z80 cycles/frame
 */
#define PENGO_CYCLES_PER_FRAME 50688u
#define PENGO_TARGET_HZ        (18432000.0 / (3.0 * 384.0 * 264.0))

#define PENGO_STATE_MAGIC   0x54534750u /* "PGST" little-endian */
#define PENGO_STATE_VERSION 1u

typedef struct {
    uint8_t        ram[0x1000]; /* 0x8000..0x8FFF (videoram, colorram, mainram, spriteram) */
    PengoHW        hw;
    PengoAudioSave audio;
} PengoStateBlob;

static uint8_t    g_rom_backup[0x8000]; /* 32 KB Sega 315-5010 decrypted DATA */
static PengoHW    g_hw;
static PengoVideo g_video;
static PengoAudio g_audio;
static Z80CPU    *g_last_cpu = NULL;

/* Sega 315-5010 decryption table from MAME src/devices/machine/segacrpt_device.cpp:957-977 */
static void decrypt_sega_315_5010_data(uint8_t *buf, size_t len) {
    static const uint8_t convtable[32][4] = {
        { 0xA0,0x80,0xA8,0x88 }, { 0x28,0xA8,0x08,0x88 },
        { 0x28,0xA8,0x08,0x88 }, { 0xA0,0x80,0xA8,0x88 },
        { 0xA0,0x80,0x20,0x00 }, { 0xA0,0x80,0x20,0x00 },
        { 0x08,0x28,0x88,0xA8 }, { 0xA0,0x80,0xA8,0x88 },
        { 0x08,0x00,0x88,0x80 }, { 0x28,0xA8,0x08,0x88 },
        { 0xA0,0x80,0x20,0x00 }, { 0x08,0x00,0x88,0x80 },
        { 0xA0,0x80,0x20,0x00 }, { 0xA0,0x80,0x20,0x00 },
        { 0xA0,0x80,0x20,0x00 }, { 0x00,0x08,0x20,0x28 },
        { 0x88,0x80,0x08,0x00 }, { 0xA0,0x80,0x20,0x00 },
        { 0x88,0x80,0x08,0x00 }, { 0x00,0x08,0x20,0x28 },
        { 0x08,0x28,0x88,0xA8 }, { 0x08,0x28,0x88,0xA8 },
        { 0xA0,0x80,0xA8,0x88 }, { 0xA0,0x80,0x20,0x00 },
        { 0x08,0x00,0x88,0x80 }, { 0x88,0x80,0x08,0x00 },
        { 0x00,0x08,0x20,0x28 }, { 0x88,0x80,0x08,0x00 },
        { 0x08,0x28,0x88,0xA8 }, { 0x08,0x28,0x88,0xA8 },
        { 0x08,0x00,0x88,0x80 }, { 0xA0,0x80,0x20,0x00 },
    };

    for (size_t a = 0; a < len; a++) {
        uint8_t src = buf[a];
        int row = (int)((a & 1u) + (((a >> 4) & 1u) << 1) + (((a >> 8) & 1u) << 2) + (((a >> 12) & 1u) << 3));
        int col = (int)(((src >> 3) & 1u) + (((src >> 5) & 1u) << 1));
        uint8_t xorval = 0u;
        if (src & 0x80u) {
            col = 3 - col;
            xorval = 0xA8u;
        }
        buf[a] = (uint8_t)((src & ~0xA8u) | (convtable[2 * row + 1][col] ^ xorval));
    }
}

static uint8_t pengo_dsw1_from_cfg(const DkongConfig *cfg) {
    /* DSW1 (0x9040 read):
     *   bit 0:   Bonus (0=30000, 1=50000)
     *   bit 1:   Demo Sounds (0=On, 1=Off)
     *   bit 2:   Cabinet (0=Upright, 1=Cocktail)
     *   bit 3,4: Lives (11=2, 10=3, 01=4, 00=5)
     *   bit 5:   Rack Test (1=Off)
     *   bit 6,7: Difficulty (11=Easy, 10=Medium, 01=Hard, 00=Hardest)
     */
    uint8_t v = 0xA0u; /* Demo sound ON, Rack Test OFF, Medium */
    if (!cfg) {
        return 0xB0u; /* 30000, Upright, 3 lives, Medium */
    }
    if (cfg->bonus >= 2) v |= 0x01u; /* 50000 */
    if (cfg->cabinet)    v |= 0x04u; /* Cocktail */
    switch (cfg->lives) {
        case 0:  v |= 0x10u; break; /* 3 lives */
        case 1:  v |= 0x08u; break; /* 4 lives */
        case 2:  v |= 0x00u; break; /* 5 lives */
        case 3:  v |= 0x00u; break; /* 5 lives (max on Pengo) */
        default: v |= 0x10u; break;
    }
    return v;
}

static uint8_t pengo_dsw2_from_cfg(const DkongConfig *cfg) {
    /* Default 1C_1C both slots = 0xCC */
    uint8_t c = 0x0Cu;
    if (cfg) {
        switch (cfg->coinage) {
            case 0: c = 0x0Cu; break; /* 1C_1C */
            case 1: c = 0x02u; break; /* 1C_2C */
            case 2: c = 0x0Au; break; /* 1C_3C */
            case 3: c = 0x06u; break; /* 1C_4C */
            case 4: c = 0x04u; break; /* 2C_1C */
            case 5: c = 0x08u; break; /* 3C_1C */
            case 6: c = 0x00u; break; /* 4C_1C */
            default: c = 0x0Cu; break;
        }
    }
    return (uint8_t)(c | (c << 4));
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

static int pengo_load_roms(const char *rom_dir) {
    static const char *const rom_names[8] = {
        "epr-1689c.ic8",
        "epr-1690b.ic7",
        "epr-1691b.ic15",
        "epr-1692b.ic14",
        "epr-1693b.ic21",
        "epr-1694b.ic20",
        "epr-5118b.ic32",
        "epr-5119c.ic31",
    };
    for (int i = 0; i < 8; i++) {
        if (!load_rom_exact(rom_dir, rom_names[i], &g_rom_backup[i * 0x1000], 0x1000)) {
            return 0;
        }
    }
    decrypt_sega_315_5010_data(g_rom_backup, sizeof(g_rom_backup));

    if (!pengo_video_load_roms(&g_video, rom_dir)) {
        return 0;
    }
    if (!pengo_audio_load_roms(&g_audio, rom_dir)) {
        return 0;
    }
    return 1;
}

/* Pengo executes a 3-byte self-modifying CB trampoline in RAM at 0x8C24:
 *   8C24: CB xx   (BIT/RES/SET b,(HL))
 *   8C26: C9      (RET)
 */
static int pengo_ram_exec(Z80CPU *c, uint16_t pc) {
    if (pc >= 0x8800u && pc <= 0x8FEBu && c->mem[pc] == 0xCBu && c->mem[pc + 2u] == 0xC9u) {
        uint8_t op = c->mem[pc + 1u];
        int x = (op >> 6) & 3;
        int b = (op >> 3) & 7;
        int z = op & 7;
        if (z == 6 && x >= 1) {
            uint16_t ea = c->hl.w;
            uint8_t v = rt_r8(c, ea);
            if (x == 1) {
                z80_bit_mem(c, b, v, (uint8_t)(ea >> 8));
                c->cycles += 22u;
            } else if (x == 2) {
                rt_w8(c, ea, (uint8_t)(v & ~(1u << b)));
                c->cycles += 25u;
            } else {
                rt_w8(c, ea, (uint8_t)(v | (1u << b)));
                c->cycles += 25u;
            }
            c->pc = rt_pop16(c);
            return 1;
        }
    }
    return 0;
}

static void pengo_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    z80_reset(cpu);
    pengo_hw_init(&g_hw);
    g_hw.dsw1 = pengo_dsw1_from_cfg(cfg);
    g_hw.dsw2 = pengo_dsw2_from_cfg(cfg);
    pengo_audio_reset(&g_audio, 0);
    g_hw.audio = &g_audio;
    pengo_hw_attach(cpu, &g_hw);
    cpu->ram_exec = pengo_ram_exec;
    cpu->missing_path = missing_path;
}

static void pengo_apply_config(const DkongConfig *cfg) {
    g_hw.dsw1 = pengo_dsw1_from_cfg(cfg);
    g_hw.dsw2 = pengo_dsw2_from_cfg(cfg);
}

static void pengo_set_inputs(const GameInputs *in) {
    /* Active-low inputs per pengo.cpp:170-195 */
    uint8_t in0 = 0xFFu;
    uint8_t in1 = 0xFFu;

    if (in->up)    in0 &= (uint8_t)~0x01u;
    if (in->down)  in0 &= (uint8_t)~0x02u;
    if (in->left)  in0 &= (uint8_t)~0x04u;
    if (in->right) in0 &= (uint8_t)~0x08u;
    if (in->jump)  in0 &= (uint8_t)~0x80u; /* Push button */

    /* Rising-edge 3-frame coin pulse (Pengo self-test rejects >9 frame coin holds) */
    if (in->coin && !g_hw.coin_prev) {
        g_hw.coin_pulse = 3u;
    }
    g_hw.coin_prev = in->coin ? 1u : 0u;
    if (g_hw.coin_pulse > 0u) {
        in0 &= (uint8_t)~0x10u;
        g_hw.coin_pulse--;
    }

    if (in->start1) in1 &= (uint8_t)~0x20u;
    if (in->start2) in1 &= (uint8_t)~0x40u;

    g_hw.in0 = in0;
    g_hw.in1 = in1;
}

static void pengo_on_vblank(Z80CPU *cpu) {
    if (g_hw.irq_mask) {
        cpu->irq_pending = 1u;
        g_hw.irq_count++;
    }
}

static int  pengo_audio_open(void)            { return pengo_audio_open_waveout(&g_audio); }
static void pengo_audio_close(void)           { pengo_audio_close_waveout(&g_audio); }
static void pengo_audio_set_muted(int m)      { g_audio.muted = m ? 1 : 0; }
static int  pengo_audio_is_muted(void)        { return g_audio.muted; }
static void pengo_audio_clear_bufs(void)      { pengo_audio_clear_buffers(&g_audio); }
static void pengo_audio_catchup_cb(uint64_t c){ pengo_audio_catchup(&g_audio, c); }
static void pengo_audio_submit_cb(void)       { pengo_audio_submit(&g_audio); }
static void pengo_audio_set_speed(double r)   { g_audio.speed_ratio = (r >= 0.85 && r <= 1.15) ? r : 1.0; }

static void pengo_render_frame(const Z80CPU *cpu) {
    pengo_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *pengo_get_framebuffer(void) {
    return g_video.fb;
}

static int pengo_save_ppm(const char *path) {
    return pengo_video_save_ppm(&g_video, path);
}

static size_t pengo_state_size(void) {
    return sizeof(PengoStateBlob);
}

static int pengo_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(PengoStateBlob)) {
        return 0;
    }
    PengoStateBlob *st = (PengoStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, &g_last_cpu->mem[0x8000], sizeof(st->ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    pengo_audio_save(&g_audio, &st->audio);
    return 1;
}

static int pengo_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                            const void *src, size_t size) {
    if (size != sizeof(PengoStateBlob)) {
        return 0;
    }
    const PengoStateBlob *st = (const PengoStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    memcpy(&cpu->mem[0x8000], st->ram, sizeof(st->ram));

    g_hw = st->hw;
    g_hw.dsw1 = pengo_dsw1_from_cfg(cfg);
    g_hw.dsw2 = pengo_dsw2_from_cfg(cfg);
    g_hw.in0 = 0xFFu;
    g_hw.in1 = 0xFFu;
    g_hw.coin_prev = 0u;
    g_hw.coin_pulse = 0u;
    pengo_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    pengo_hw_attach(cpu, &g_hw);
    cpu->ram_exec = pengo_ram_exec;
    cpu->missing_path = missing_path;
    return 1;
}

static void pengo_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu | wsg_wr=%llu peak=%d",
           (unsigned long long)g_hw.irq_count,
           (unsigned long long)g_audio.wsg.st.reg_writes,
           (int)g_audio.peak_sample);
}

static const GameDriver g_pengo_driver = {
    .id                  = "pengo",
    .title               = "Pengo (Japan, 315-5010, rev C)",
    .default_cfg         = "games/pengo/pengo.cfg",
    .default_rom_dir     = "rom/pengo",
    .default_missing     = "faltantes_pengo.txt",
    .default_quicksave   = "quicksave_pengo.bin",
    .default_shot        = "screenshot_pengo.ppm",
    .fb_w                = PENGO_FB_W,
    .fb_h                = PENGO_FB_H,
    .target_hz           = PENGO_TARGET_HZ,
    .cycles_per_frame    = PENGO_CYCLES_PER_FRAME,
    .state_magic         = PENGO_STATE_MAGIC,
    .state_version       = PENGO_STATE_VERSION,
    .load_roms           = pengo_load_roms,
    .reset               = pengo_reset,
    .apply_config        = pengo_apply_config,
    .set_inputs          = pengo_set_inputs,
    .on_vblank           = pengo_on_vblank,
    .audio_open          = pengo_audio_open,
    .audio_close         = pengo_audio_close,
    .audio_set_muted     = pengo_audio_set_muted,
    .audio_is_muted      = pengo_audio_is_muted,
    .audio_clear_buffers = pengo_audio_clear_bufs,
    .audio_catchup       = pengo_audio_catchup_cb,
    .audio_submit        = pengo_audio_submit_cb,
    .audio_set_speed     = pengo_audio_set_speed,
    .render_frame        = pengo_render_frame,
    .get_framebuffer     = pengo_get_framebuffer,
    .save_ppm            = pengo_save_ppm,
    .state_size          = pengo_state_size,
    .save_state          = pengo_save_state,
    .load_state          = pengo_load_state,
    .print_test_stats    = pengo_print_test_stats,
};

const GameDriver *game_get_driver(void) {
    return &g_pengo_driver;
}

#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"
#include "m6502_gen.h"

/* Clean-room Renegade (US, Technos Japan / Taito 1986) game driver (BSD-3-Clause). */

#define RENEGADE_STATE_MAGIC   0x454E4552u /* "RENE" little-endian */
#define RENEGADE_STATE_VERSION 1u

typedef struct {
    uint8_t           ram[0x3200]; /* 0x0000..0x31FF: work, FG, sprite, BG, palette RAM */
    uint8_t           rom_bank;
    uint8_t           flip_screen;
    uint8_t           vblank;
    uint8_t           pad0;
    uint16_t          scrollx;
    uint16_t          pad1;
    RenegadeMcuSave   mcu;
    RenegadeAudioSave audio;
} RenegadeStateBlob;

static uint8_t       g_fixed_rom[0x8000]; /* nb-5.ic51 (32 KB @ 0x8000..0xFFFF) */
static uint8_t       g_banks[0x8000];     /* na-5.ic52 (2 x 16 KB @ 0x4000..0x7FFF) */
static RenegadeHW    g_hw;
static RenegadeVideo g_video;
static RenegadeAudio g_audio;
static M6502CPU     *g_last_cpu = NULL;
static int           g_frame_rendered = 0;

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

static uint8_t renegade_dsw1_from_cfg(const DkongConfig *cfg) {
    /* MAME renegade.cpp:560-585 (active-low DIPs):
     *   bits 0-1: Coin A (0x00=2C/1C, 0x03=1C/1C, 0x02=1C/2C, 0x01=1C/3C)
     *   bits 2-3: Coin B (same shifted <<2)
     *   bit 4:    Lives  (0x10=1, 0x00=2)
     *   bit 5:    Bonus  (0x20=30k, 0x00=None)
     *   bit 6:    Cabinet (0x00=Upright, 0x40=Cocktail)
     *   bit 7:    Flip Screen (0x80=Off)
     */
    uint8_t c = 0x03u;
    if (cfg) {
        switch (cfg->coinage) {
            case 0:  c = 0x03u; break; /* 1C_1C */
            case 1:  c = 0x00u; break; /* 2C_1C */
            case 5:  c = 0x02u; break; /* 1C_2C */
            case 6:  c = 0x01u; break; /* 1C_3C */
            default: c = 0x03u; break;
        }
    }
    uint8_t v = (uint8_t)(0x80u | c | (c << 2)); /* Flip Off */
    if (!cfg || cfg->lives <= 1) {
        v |= 0x10u; /* 1 life */
    }
    if (!cfg || cfg->bonus > 0) {
        v |= 0x20u; /* 30k bonus */
    }
    if (cfg && !cfg->cabinet) {
        v |= 0x40u; /* Cocktail */
    }
    return v;
}

static uint8_t renegade_dsw2_diff_from_cfg(const DkongConfig *cfg) {
    /* MAME renegade.cpp:547-552: 0x02=Easy, 0x03=Normal, 0x01=Hard, 0x00=Very Hard */
    if (!cfg) return 0x03u;
    switch (cfg->difficulty) {
        case 0:  return 0x02u;
        case 1:  return 0x03u;
        case 2:  return 0x01u;
        default: return 0x00u;
    }
}

static int drv_load_roms(const char *rom_dir) {
    if (!load_rom_exact(rom_dir, "na-5.ic52", g_banks, sizeof(g_banks))) return 0;
    if (!load_rom_exact(rom_dir, "nb-5.ic51", g_fixed_rom, sizeof(g_fixed_rom))) return 0;
    if (!load_rom_exact(rom_dir, "nz-5.ic97", g_hw.mcu_rom, sizeof(g_hw.mcu_rom))) return 0;
    if (!renegade_video_load_roms(&g_video, rom_dir)) return 0;
    if (!renegade_audio_load_roms(&g_audio, rom_dir)) return 0;
    renegade_audio_bind(&g_audio);
    return 1;
}

static void drv_apply_config(const DkongConfig *cfg) {
    g_hw.dsw1      = renegade_dsw1_from_cfg(cfg);
    g_hw.dsw2_diff = renegade_dsw2_diff_from_cfg(cfg);
}

static void drv_reset_m6502(M6502CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x8000u], g_fixed_rom, sizeof(g_fixed_rom));
    cpu->decimal_disabled = 0u; /* Real MOS 6502: BCD enabled */

    renegade_hw_init(&g_hw);
    g_hw.banks = g_banks;
    renegade_hw_apply_bank(cpu, &g_hw, 0u);
    drv_apply_config(cfg);

    renegade_audio_bind(&g_audio);
    renegade_audio_reset(&g_audio);
    g_hw.audio = &g_audio;

    renegade_hw_attach(cpu, &g_hw);
    m6502_reset(cpu);
    cpu->missing_path = missing_path;
    g_frame_rendered = 0;
}

static void drv_set_inputs(const GameInputs *in) {
    /* MAME renegade.cpp:524-560 (active-low):
     *   IN0:  0x01=R, 0x02=L, 0x04=U, 0x08=D, 0x10=Btn1(LeftAtk), 0x20=Btn2(Jump), 0x40=S1, 0x80=S2
     *   IN1:  0x40=Coin1, 0x80=Coin2
     *   DSW2: 0x04=P1 Btn3(RightAtk), 0x08=P2 Btn3
     */
    uint8_t in0 = 0xFFu;
    uint8_t in1 = 0xFFu;
    uint8_t b3  = 0x0Cu;

    if (in) {
        if (in->right)   in0 &= (uint8_t)~0x01u;
        if (in->left)    in0 &= (uint8_t)~0x02u;
        if (in->up)      in0 &= (uint8_t)~0x04u;
        if (in->down)    in0 &= (uint8_t)~0x08u;
        if (in->jump)    in0 &= (uint8_t)~0x10u; /* Button 1: Left Attack */
        if (in->button2) in0 &= (uint8_t)~0x20u; /* Button 2: Jump */
        if (in->button3) b3  &= (uint8_t)~0x04u; /* Button 3: Right Attack */
        if (in->start1)  in0 &= (uint8_t)~0x40u;
        if (in->start2)  in0 &= (uint8_t)~0x80u;

        /* Rising-edge 3-frame coin pulse on Coin1 (IN1 bit 6) */
        if (in->coin && !g_hw.coin_prev) {
            g_hw.coin_pulse = 3u;
        }
        g_hw.coin_prev = in->coin ? 1u : 0u;
        if (g_hw.coin_pulse > 0u) {
            in1 &= (uint8_t)~0x40u;
            g_hw.coin_pulse--;
        }
    }

    g_hw.in0       = in0;
    g_hw.in1       = in1;
    g_hw.btn3_bits = b3;
}

static void drv_run_frame_m6502(M6502CPU *cpu, uint64_t target_cycles) {
    uint64_t base_cyc = (target_cycles > RENEGADE_CYCLES_PER_FRAME)
                      ? (target_cycles - RENEGADE_CYCLES_PER_FRAME)
                      : 0u;
    g_frame_rendered = 0;

    for (int line = 0; line < RENEGADE_SCANLINES; line++) {
        g_hw.vblank = (line < 19 || line >= 257) ? 1u : 0u;

        /* MAME renegade.cpp:469-478 */
        if (line == 265) {
            m6502_set_nmi(cpu, 1);
            g_hw.nmi_count++;
        }
        if (line == 16 || (line > 32 && (line & 0x0F) == 8)) {
            m6502_set_irq(cpu, 1);
            g_hw.irq_count++;
        }

        uint64_t line_end = base_cyc + (uint64_t)(line + 1) * RENEGADE_CYC_PER_LINE;
        if (cpu->cycles < line_end && !cpu->stop) {
            game_m6502_run(cpu, line_end);
        }
        taito68705_run(&g_hw.mcu, cpu->cycles / 2u);

        if (line == 257) {
            renegade_video_render(&g_video, cpu->mem, g_hw.scrollx, g_hw.flip_screen);
            g_frame_rendered = 1;
        }
        if (cpu->stop) {
            break;
        }
    }
    renegade_audio_catchup_ctx(&g_audio, cpu->cycles);
}

static void drv_on_vblank_m6502(M6502CPU *cpu) {
    (void)cpu;
}

static void drv_render_frame_m6502(const M6502CPU *cpu) {
    if (!g_frame_rendered) {
        renegade_video_render(&g_video, cpu->mem, g_hw.scrollx, g_hw.flip_screen);
    }
    g_frame_rendered = 0;
}

static const uint32_t *drv_get_framebuffer(void) {
    return renegade_video_framebuffer(&g_video);
}

static int drv_save_ppm(const char *path) {
    return renegade_video_save_ppm(&g_video, path);
}

static size_t drv_state_size(void) {
    return sizeof(RenegadeStateBlob);
}

static int drv_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(RenegadeStateBlob)) {
        return 0;
    }
    RenegadeStateBlob *st = (RenegadeStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->ram, g_last_cpu->mem, sizeof(st->ram));
    st->rom_bank    = g_hw.rom_bank;
    st->flip_screen = g_hw.flip_screen;
    st->vblank      = g_hw.vblank;
    st->scrollx     = g_hw.scrollx;
    renegade_hw_save_mcu(&g_hw.mcu, &st->mcu);
    renegade_audio_save(&g_audio, &st->audio);
    return 1;
}

static int drv_load_state_m6502(M6502CPU *cpu, const DkongConfig *cfg,
                                const char *missing_path,
                                const void *src, size_t size) {
    if (size != sizeof(RenegadeStateBlob)) {
        return 0;
    }
    const RenegadeStateBlob *st = (const RenegadeStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, st->ram, sizeof(st->ram));
    memcpy(&cpu->mem[0x8000u], g_fixed_rom, sizeof(g_fixed_rom));
    cpu->decimal_disabled = 0u;

    g_hw.banks       = g_banks;
    g_hw.flip_screen = st->flip_screen;
    g_hw.vblank      = st->vblank;
    g_hw.scrollx     = st->scrollx;
    g_hw.coin_prev   = 0u;
    g_hw.coin_pulse  = 0u;
    renegade_hw_apply_bank(cpu, &g_hw, st->rom_bank);
    drv_apply_config(cfg);
    taito68705_init(&g_hw.mcu, g_hw.mcu_rom);
    renegade_hw_load_mcu(&g_hw.mcu, &st->mcu);

    renegade_audio_bind(&g_audio);
    renegade_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;

    renegade_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    g_frame_rendered = 0;
    return 1;
}

static void drv_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("nmi=%llu irq=%llu bsw=%llu mcu_rw=%llu/%llu | cmd=%llu snd_irq=%llu snd_firq=%llu adpcm=%llu/%llu snd_miss=%llu(0x%04X) | peak=%d",
           (unsigned long long)g_hw.nmi_count,
           (unsigned long long)g_hw.irq_count,
           (unsigned long long)g_hw.bank_switches,
           (unsigned long long)g_hw.mcu_reads,
           (unsigned long long)g_hw.mcu_writes,
           (unsigned long long)g_hw.sound_cmds,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned long long)g_audio.snd_firqs,
           (unsigned long long)g_audio.adpcm_starts,
           (unsigned long long)g_audio.adpcm_steps,
           (unsigned long long)g_audio.snd_missing,
           (unsigned)g_audio.snd_cpu.missing_key,
           (int)g_audio.peak_sample);
}

static const GameDriver g_renegade_driver = {
    .id                 = "renegade",
    .title              = "Renegade (US)",
    .default_cfg        = "games/renegade/renegade.cfg",
    .default_rom_dir    = "rom/renegade",
    .default_missing    = "faltantes_renegade.txt",
    .default_quicksave  = "quicksave_renegade.bin",
    .default_shot       = "screenshot_renegade.ppm",
    .fb_w               = RENEGADE_FB_W,
    .fb_h               = RENEGADE_FB_H,
    .target_hz          = RENEGADE_TARGET_HZ,
    .cycles_per_frame   = RENEGADE_CYCLES_PER_FRAME,
    .state_magic        = RENEGADE_STATE_MAGIC,
    .state_version      = RENEGADE_STATE_VERSION,
    .load_roms          = drv_load_roms,
    .apply_config       = drv_apply_config,
    .set_inputs         = drv_set_inputs,
    .audio_open         = renegade_audio_open,
    .audio_close        = renegade_audio_close,
    .audio_set_muted    = renegade_audio_set_muted,
    .audio_is_muted     = renegade_audio_is_muted,
    .audio_clear_buffers= renegade_audio_clear_buffers,
    .audio_catchup      = renegade_audio_catchup,
    .audio_submit       = renegade_audio_submit,
    .audio_set_speed    = renegade_audio_set_speed,
    .get_framebuffer    = drv_get_framebuffer,
    .save_ppm           = drv_save_ppm,
    .state_size         = drv_state_size,
    .save_state         = drv_save_state,
    .print_test_stats   = drv_print_test_stats,
    .num_buttons        = 3,
    .btn1_label         = "Left Attack",
    .btn2_label         = "Jump",
    .btn3_label         = "Right Attack",
    .has_difficulty     = 1,
    .has_overclock      = 0,
    .reset_m6502        = drv_reset_m6502,
    .on_vblank_m6502    = drv_on_vblank_m6502,
    .render_frame_m6502 = drv_render_frame_m6502,
    .load_state_m6502   = drv_load_state_m6502,
    .run_frame_m6502    = drv_run_frame_m6502,
};

const GameDriver *game_get_driver(void) {
    return &g_renegade_driver;
}

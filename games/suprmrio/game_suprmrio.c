#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "ppu.h"
#include "apu.h"

/* Exact VS. UniSystem NTSC RP2A03 / RP2C04 timing from MAME vsnes.cpp:
 *   XTAL         = 21.477272 MHz
 *   RP2A03 CPU   = XTAL / 12 = 1.7897727 MHz
 *   Pixel clock  = XTAL / 4  = 5.369318 MHz, HTOTAL=341, VTOTAL=262 -> 60.0988 Hz
 *   Cycles/frame = (341 * 262) / 3 = 29,780.67 (~29,781)
 */
#define SUPRMRIO_CYCLES_PER_FRAME 29781u
#define SUPRMRIO_TARGET_HZ        (21477272.727272 / (4.0 * 341.0 * 262.0))

#define SUPRMRIO_STATE_MAGIC   0x54534D53u /* "SMST" little-endian */
#define SUPRMRIO_STATE_VERSION 1u

typedef struct {
    uint8_t          ram[0x0800];   /* $0000..$07FF */
    uint8_t          nvram[0x0800]; /* $6000..$67FF */
    SuprmrioHWState  hw;
    SuprmrioPPUState ppu;
    SuprmrioApuSave  apu;
} SuprmrioStateBlob;

static uint8_t     g_prg_rom[0x8000]; /* $8000..$FFFF (32 KB) */
static SuprmrioHW  g_hw;
static SuprmrioPPU g_ppu;
static SuprmrioApu g_apu;
static M6502CPU   *g_last_cpu = NULL;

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

static uint8_t sm_dsw0_from_cfg(const DkongConfig *cfg) {
    /* MAME vsnes.cpp INPUT_PORTS_START(suprmrio) (active-HIGH):
     *   0x07 Coinage (0=1C/1C, 4=2C/1C, 2=3C/1C, 6=1C/2C, 1=1C/3C, 5=1C/4C, 3=1C/5C, 7=Free Play)
     *   0x08 Lives (0=3, 8=2)
     *   0x30 Bonus (00=100, 20=150, 10=200, 30=250 coins)
     *   0x40 Timer (00=Slow, 40=Fast)
     *   0x80 Continue Lives (00=4, 80=3)
     */
    uint8_t coin  = 0x00u; /* 1C/1C */
    uint8_t lives = 0x00u; /* 3 lives */
    uint8_t bonus = 0x10u; /* 200 coins */
    uint8_t timer = 0x00u; /* Slow */

    if (cfg) {
        switch (cfg->coinage) {
            case 0: coin = 0x00u; break;
            case 1: coin = 0x04u; break;
            case 2: coin = 0x02u; break;
            case 3: coin = 0x02u; break;
            case 4: coin = 0x07u; break;
            case 5: coin = 0x06u; break;
            case 6: coin = 0x01u; break;
            case 7: coin = 0x05u; break;
            default: coin = 0x00u; break;
        }
        lives = (cfg->lives <= 2) ? 0x08u : 0x00u;
        switch (cfg->bonus) {
            case 7000:  bonus = 0x00u; break;
            case 10000: bonus = 0x20u; break;
            case 15000: bonus = 0x10u; break;
            case 20000: bonus = 0x30u; break;
            default:    bonus = 0x10u; break;
        }
        timer = (cfg->difficulty >= 2) ? 0x40u : 0x00u;
    }
    return (uint8_t)(coin | lives | bonus | timer);
}

static int sm_load_roms(const char *rom_dir) {
    if (!load_exact(rom_dir, "1d", &g_prg_rom[0x0000], 0x2000u) ||
        !load_exact(rom_dir, "1c", &g_prg_rom[0x2000], 0x2000u) ||
        !load_exact(rom_dir, "1b", &g_prg_rom[0x4000], 0x2000u) ||
        !load_exact(rom_dir, "1a", &g_prg_rom[0x6000], 0x2000u)) {
        return 0;
    }
    memset(&g_apu, 0, sizeof(g_apu));
    suprmrio_apu_bind(&g_apu);
    g_apu.enabled = 1;
    g_apu.muted = 0;
    g_apu.speed_ratio = 1.0;
    suprmrio_apu_reset(&g_apu, g_prg_rom);
    return suprmrio_ppu_load_roms(&g_ppu, rom_dir);
}

static void sm_apply_config(const DkongConfig *cfg) {
    g_hw.dsw0 = sm_dsw0_from_cfg(cfg);
}

static void sm_reset_m6502(M6502CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu, 0, sizeof(*cpu));
    memcpy(&cpu->mem[0x8000], g_prg_rom, sizeof(g_prg_rom));
    cpu->decimal_disabled = 1u; /* Ricoh RP2A03 has no BCD mode */

    suprmrio_ppu_reset(&g_ppu);
    suprmrio_apu_bind(&g_apu);
    suprmrio_apu_reset(&g_apu, g_prg_rom);
    suprmrio_hw_reset(&g_hw);
    g_hw.ppu = &g_ppu;
    g_hw.apu = &g_apu;
    sm_apply_config(cfg);
    suprmrio_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    m6502_reset(cpu);
}

static void sm_set_inputs(const GameInputs *in) {
    /* Active-HIGH VS_UNI_JOYSTICK: A=0x01, B=0x02, Start=0x04, U=0x10, D=0x20, L=0x40, R=0x80 */
    uint8_t p1 = 0u;
    if (in->jump)    p1 |= 0x01u; /* A: Jump */
    if (in->button2) p1 |= 0x02u; /* B: Run / Fire */
    if (in->start1)  p1 |= 0x04u;
    if (in->up)      p1 |= 0x10u;
    if (in->down)    p1 |= 0x20u;
    if (in->left)    p1 |= 0x40u;
    if (in->right)   p1 |= 0x80u;

    uint8_t p2 = 0u;
    if (in->start2)  p2 |= 0x04u;

    uint8_t coins = 0u;
    if (in->coin)    coins |= 0x20u; /* Coin 1 */

    g_hw.in0      = p1;
    g_hw.in1      = p2;
    g_hw.coins_in = coins;
}

static void sm_run_frame_m6502(M6502CPU *cpu, uint64_t target_cycles) {
    suprmrio_hw_run_frame(cpu, &g_hw, target_cycles);
}

static void sm_on_vblank_m6502(M6502CPU *cpu) {
    (void)cpu; /* Scanline-driven inside suprmrio_hw_run_frame */
}

static void sm_render_frame_m6502(const M6502CPU *cpu) {
    (void)cpu; /* Framebuffer rendered scanline-by-scanline during execution */
}

static const uint32_t *sm_get_framebuffer(void) {
    return g_ppu.fb;
}

static int sm_save_ppm(const char *path) {
    return suprmrio_ppu_save_ppm(&g_ppu, path);
}

static size_t sm_state_size(void) {
    return sizeof(SuprmrioStateBlob);
}

static int sm_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(SuprmrioStateBlob)) return 0;
    SuprmrioStateBlob *st = (SuprmrioStateBlob *)dst;
    memcpy(st->ram,   &g_last_cpu->mem[0x0000], sizeof(st->ram));
    memcpy(st->nvram, &g_last_cpu->mem[0x6000], sizeof(st->nvram));
    st->hw  = g_hw.state;
    st->ppu = g_ppu.st;
    suprmrio_apu_save(&g_apu, &st->apu);
    return 1;
}

static int sm_load_state_m6502(M6502CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(SuprmrioStateBlob)) return 0;
    const SuprmrioStateBlob *st = (const SuprmrioStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0000], st->ram,   sizeof(st->ram));
    memcpy(&cpu->mem[0x6000], st->nvram, sizeof(st->nvram));
    memcpy(&cpu->mem[0x8000], g_prg_rom, sizeof(g_prg_rom));

    g_hw.state = st->hw;
    g_ppu.st   = st->ppu;
    suprmrio_apu_bind(&g_apu);
    suprmrio_apu_restore(&g_apu, &st->apu, g_prg_rom);
    g_hw.ppu = &g_ppu;
    g_hw.apu = &g_apu;
    sm_apply_config(cfg);
    g_hw.in0 = 0u;
    g_hw.in1 = 0u;
    g_hw.coins_in = 0u;
    suprmrio_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void sm_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("nmi=%llu s0=%llu apu_wr=%llu peak=%d",
           (unsigned long long)g_ppu.nmi_count,
           (unsigned long long)g_ppu.sprite0_hits,
           (unsigned long long)g_apu.reg_writes,
           (int)g_apu.peak_sample);
}

static const GameDriver g_suprmrio_driver = {
    .id                  = "suprmrio",
    .title               = "Vs. Super Mario Bros.",
    .default_cfg         = "games/suprmrio/suprmrio.cfg",
    .default_rom_dir     = "rom/suprmrio",
    .default_missing     = "faltantes_suprmrio.txt",
    .default_quicksave   = "quicksave_suprmrio.bin",
    .default_shot        = "screenshot_suprmrio.ppm",
    .fb_w                = SUPRMRIO_FB_W,
    .fb_h                = SUPRMRIO_FB_H,
    .target_hz           = SUPRMRIO_TARGET_HZ,
    .cycles_per_frame    = SUPRMRIO_CYCLES_PER_FRAME,
    .state_magic         = SUPRMRIO_STATE_MAGIC,
    .state_version       = SUPRMRIO_STATE_VERSION,
    .load_roms           = sm_load_roms,
    .apply_config        = sm_apply_config,
    .set_inputs          = sm_set_inputs,
    .audio_open          = suprmrio_apu_open,
    .audio_close         = suprmrio_apu_close,
    .audio_set_muted     = suprmrio_apu_set_muted,
    .audio_is_muted      = suprmrio_apu_is_muted,
    .audio_clear_buffers = suprmrio_apu_clear_buffers,
    .audio_catchup       = suprmrio_apu_catchup,
    .audio_submit        = suprmrio_apu_submit,
    .audio_set_speed     = suprmrio_apu_set_speed,
    .get_framebuffer     = sm_get_framebuffer,
    .save_ppm            = sm_save_ppm,
    .state_size          = sm_state_size,
    .save_state          = sm_save_state,
    .print_test_stats    = sm_print_test_stats,
    .num_buttons         = 2,
    .btn1_label          = "Jump (A)",
    .btn2_label          = "Run / Fire (B)",
    .has_difficulty      = 1,
    .reset_m6502         = sm_reset_m6502,
    .run_frame_m6502     = sm_run_frame_m6502,
    .on_vblank_m6502     = sm_on_vblank_m6502,
    .render_frame_m6502  = sm_render_frame_m6502,
    .load_state_m6502    = sm_load_state_m6502,
};

const GameDriver *game_get_driver(void) {
    return &g_suprmrio_driver;
}

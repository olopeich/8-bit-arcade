#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

#define ATETRIS_STATE_MAGIC   0x54535441u /* "ATST" little-endian */
#define ATETRIS_STATE_VERSION 1u

typedef struct {
    uint8_t          ram[0x1000];    /* 0x0000..0x0FFF */
    uint8_t          vram[0x1000];   /* 0x1000..0x1FFF */
    uint8_t          palram[0x0100]; /* 0x2000..0x20FF */
    AtetrisHWState   hw;
    AtetrisAudioSave audio;
} AtetrisStateBlob;

static uint8_t      g_prg_rom[0x10000]; /* full 64 KB 136066-1100.45f */
static AtetrisHW    g_hw;
static AtetrisVideo g_video;
static AtetrisAudio g_audio;
static M6502CPU    *g_last_cpu = NULL;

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

static int at_load_roms(const char *rom_dir) {
    if (!load_exact(rom_dir, "136066-1100.45f", g_prg_rom, sizeof(g_prg_rom))) {
        return 0;
    }
    memset(&g_audio, 0, sizeof(g_audio));
    atetris_audio_bind(&g_audio);
    g_audio.enabled     = 1;
    g_audio.muted       = 0;
    g_audio.speed_ratio = 1.0;
    atetris_audio_reset(&g_audio);
    return atetris_video_load_roms(&g_video, rom_dir);
}

static void at_apply_config(const DkongConfig *cfg) {
    (void)cfg; /* Atari Tetris has no gameplay DIP switches (only Freeze/Test) */
}

static void at_reset_m6502(M6502CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu, 0, sizeof(*cpu));
    /* Copy initial Bank 1 (0x4000..0x7FFF) + Fixed ROM (0x8000..0xFFFF) */
    memcpy(&cpu->mem[0x4000], &g_prg_rom[0x4000], 0xC000u);
    cpu->decimal_disabled = 0u; /* Real MOS 6502: BCD mode enabled */

    atetris_audio_bind(&g_audio);
    atetris_audio_reset(&g_audio);
    atetris_hw_reset(&g_hw);
    g_hw.prg_rom = g_prg_rom;
    g_hw.audio   = &g_audio;
    at_apply_config(cfg);
    atetris_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    m6502_reset(cpu);
}

static void at_set_inputs(const GameInputs *in) {
    /* Active-HIGH IN0 (POKEY #1 ALLPOT; bit 6 VBlank injected in hw.c) */
    uint8_t in0 = 0u;
    if (in->coin) in0 |= 0x02u; /* Coin 1 */

    /* Active-HIGH IN1 (POKEY #2 ALLPOT).
     * On JAMMA, P1 Start and P1 Rotate share bit 0x01.
     */
    uint8_t in1 = 0u;
    if (in->start1 || in->jump) in1 |= 0x01u;
    if (in->down)               in1 |= 0x02u;
    if (in->right)              in1 |= 0x04u;
    if (in->left)               in1 |= 0x08u;
    if (in->start2)             in1 |= 0x10u;

    g_hw.in0_buttons = in0;
    g_hw.in1         = in1;
}

static void at_run_frame_m6502(M6502CPU *cpu, uint64_t target_cycles) {
    atetris_hw_run_frame(cpu, &g_hw, target_cycles);
}

static void at_on_vblank_m6502(M6502CPU *cpu) {
    (void)cpu; /* 32V IRQs driven inside atetris_hw_run_frame */
}

static void at_render_frame_m6502(const M6502CPU *cpu) {
    atetris_video_render(&g_video, &cpu->mem[0x1000], &cpu->mem[0x2000]);
}

static const uint32_t *at_get_framebuffer(void) {
    return g_video.fb;
}

static int at_save_ppm(const char *path) {
    return atetris_video_save_ppm(&g_video, path);
}

static size_t at_state_size(void) {
    return sizeof(AtetrisStateBlob);
}

static int at_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(AtetrisStateBlob)) return 0;
    AtetrisStateBlob *st = (AtetrisStateBlob *)dst;
    memcpy(st->ram,    &g_last_cpu->mem[0x0000], sizeof(st->ram));
    memcpy(st->vram,   &g_last_cpu->mem[0x1000], sizeof(st->vram));
    memcpy(st->palram, &g_last_cpu->mem[0x2000], sizeof(st->palram));
    st->hw = g_hw.state;
    atetris_audio_save(&g_audio, &st->audio);
    return 1;
}

static int at_load_state_m6502(M6502CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(AtetrisStateBlob)) return 0;
    const AtetrisStateBlob *st = (const AtetrisStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0000], st->ram,    sizeof(st->ram));
    memcpy(&cpu->mem[0x1000], st->vram,   sizeof(st->vram));
    memcpy(&cpu->mem[0x2000], st->palram, sizeof(st->palram));
    memcpy(&cpu->mem[0x4000], &g_prg_rom[0x4000], 0xC000u);
    cpu->decimal_disabled = 0u;

    g_hw.state       = st->hw;
    g_hw.prg_rom     = g_prg_rom;
    g_hw.audio       = &g_audio;
    g_hw.in0_buttons = 0u;
    g_hw.in1         = 0u;
    atetris_audio_bind(&g_audio);
    atetris_audio_restore(&g_audio, &st->audio);
    at_apply_config(cfg);
    atetris_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void at_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu slap=%llu pokey1_wr=%llu pokey2_wr=%llu peak=%d",
           (unsigned long long)g_hw.irq_count,
           (unsigned long long)g_hw.state.slapstic.switches,
           (unsigned long long)g_audio.pokey[0].reg_writes,
           (unsigned long long)g_audio.pokey[1].reg_writes,
           (int)g_audio.peak_sample);
}

static const GameDriver g_atetris_driver = {
    .id                  = "atetris",
    .title               = "Tetris (Atari)",
    .default_cfg         = "games/atetris/atetris.cfg",
    .default_rom_dir     = "rom/atetris",
    .default_missing     = "faltantes_atetris.txt",
    .default_quicksave   = "quicksave_atetris.bin",
    .default_shot        = "screenshot_atetris.ppm",
    .fb_w                = ATETRIS_FB_W,
    .fb_h                = ATETRIS_FB_H,
    .target_hz           = ATETRIS_TARGET_HZ,
    .cycles_per_frame    = ATETRIS_CYCLES_PER_FRAME,
    .state_magic         = ATETRIS_STATE_MAGIC,
    .state_version       = ATETRIS_STATE_VERSION,
    .load_roms           = at_load_roms,
    .apply_config        = at_apply_config,
    .set_inputs          = at_set_inputs,
    .audio_open          = atetris_audio_open,
    .audio_close         = atetris_audio_close,
    .audio_set_muted     = atetris_audio_set_muted,
    .audio_is_muted      = atetris_audio_is_muted,
    .audio_clear_buffers = atetris_audio_clear_buffers,
    .audio_catchup       = atetris_audio_catchup,
    .audio_submit        = atetris_audio_submit,
    .audio_set_speed     = atetris_audio_set_speed,
    .get_framebuffer     = at_get_framebuffer,
    .save_ppm            = at_save_ppm,
    .state_size          = at_state_size,
    .save_state          = at_save_state,
    .print_test_stats    = at_print_test_stats,
    .num_buttons         = 1,
    .btn1_label          = "Rotate",
    .btn2_label          = NULL,
    .has_difficulty      = 0,
    .reset_m6502         = at_reset_m6502,
    .run_frame_m6502     = at_run_frame_m6502,
    .on_vblank_m6502     = at_on_vblank_m6502,
    .render_frame_m6502  = at_render_frame_m6502,
    .load_state_m6502    = at_load_state_m6502,
};

const GameDriver *game_get_driver(void) {
    return &g_atetris_driver;
}

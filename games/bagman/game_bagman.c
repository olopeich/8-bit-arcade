#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Bagman timing from MAME src/mame/valadon/bagman.h:
 *   BAGMAN_MAIN_CLOCK = 18.432 MHz
 *   BAGMAN_HCLK       = 6.144 MHz
 *   Z80 (BAGMAN_H0)   = 3.072 MHz
 *   HTOTAL = 384, VTOTAL = 264 -> 60.60606 Hz, 50,688 Z80 cycles/frame
 */
#define BAGMAN_CYCLES_PER_FRAME 50688u
#define BAGMAN_TARGET_HZ        (6144000.0 / (384.0 * 264.0))

#define BAGMAN_STATE_MAGIC   0x54534D42u /* "BMST" little-endian */
#define BAGMAN_STATE_VERSION 1u

typedef struct {
    uint8_t         work_ram[0x0800];  /* 0x6000-0x67FF */
    uint8_t         video_ram[0x0400]; /* 0x9000-0x93FF */
    uint8_t         color_ram[0x0400]; /* 0x9800-0x9BFF (incl. sprites) */
    BagmanHW        hw;
    BagmanAudioSave audio;
} BagmanStateBlob;

static uint8_t     g_rom_backup[0x6000];
static BagmanHW    g_hw;
static BagmanVideo g_video;
static BagmanAudio g_audio;
static Z80CPU     *g_last_cpu = NULL;

static int load_rom_chunk(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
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

static uint8_t bagman_dsw(const DkongConfig *cfg) {
    /* MAME INPUT_PORTS_START(bagman):
     *   0x03: Lives (3=2, 2=3, 1=4, 0=5)
     *   0x04: Coinage (4=1C/1C, 0=2C/1C)
     *   0x18: Difficulty (18=Easy, 10=Medium, 08=Hard, 00=Hardest)
     *   0x20: Language (20=English, 00=French)
     *   0x40: Bonus life (40=30000, 00=40000)
     *   0x80: Cabinet (80=Upright, 00=Cocktail)
     */
    uint8_t dsw = 0x20u; /* English */
    if (cfg->lives <= 2)      dsw |= 0x03u;
    else if (cfg->lives == 3) dsw |= 0x02u;
    else if (cfg->lives == 4) dsw |= 0x01u;

    if (cfg->coinage != 1) { /* 1 = 2C_1C */
        dsw |= 0x04u;
    }

    switch (cfg->difficulty) {
        case 0:  dsw |= 0x18u; break; /* Easy */
        case 1:  dsw |= 0x10u; break; /* Medium */
        case 2:  dsw |= 0x08u; break; /* Hard */
        default: dsw |= 0x00u; break; /* Hardest */
    }

    if (cfg->bonus < 15000) {
        dsw |= 0x40u; /* 30000 */
    }
    if (cfg->cabinet) {
        dsw |= 0x80u; /* Upright */
    }
    return dsw;
}

static int bm_load_roms(const char *rom_dir) {
    memset(g_rom_backup, 0xFF, sizeof(g_rom_backup));
    if (!load_rom_chunk(rom_dir, "e9_b05.bin",  &g_rom_backup[0x0000], 0x1000) ||
        !load_rom_chunk(rom_dir, "f9_b06.bin",  &g_rom_backup[0x1000], 0x1000) ||
        !load_rom_chunk(rom_dir, "f9_b07.bin",  &g_rom_backup[0x2000], 0x1000) ||
        !load_rom_chunk(rom_dir, "k9_b08.bin",  &g_rom_backup[0x3000], 0x1000) ||
        !load_rom_chunk(rom_dir, "m9_b09s.bin", &g_rom_backup[0x4000], 0x1000) ||
        !load_rom_chunk(rom_dir, "n9_b10.bin",  &g_rom_backup[0x5000], 0x1000)) {
        return 0;
    }
    if (!bagman_video_load_roms(&g_video, rom_dir)) {
        return 0;
    }
    if (!bagman_audio_load_roms(&g_audio, rom_dir)) {
        return 0;
    }
    return 1;
}

static void bm_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    z80_reset(cpu);
    cpu->irq_vec = 0x0038u; /* IM 1 */
    bagman_hw_init(&g_hw);
    g_hw.dsw = bagman_dsw(cfg);
    bagman_audio_reset(&g_audio, 0);
    g_hw.audio = &g_audio;
    bagman_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void bm_apply_config(const DkongConfig *cfg) {
    g_hw.dsw = bagman_dsw(cfg);
}

static void bm_set_inputs(const GameInputs *in) {
    /* MAME INPUT_PORTS_START(bagman): active-LOW on AY-3-8910 Port A / Port B */
    uint8_t p1 = 0xFFu;
    if (in->coin)   p1 &= (uint8_t)(~0x01u);
    if (in->start1) p1 &= (uint8_t)(~0x04u);
    if (in->left)   p1 &= (uint8_t)(~0x08u);
    if (in->right)  p1 &= (uint8_t)(~0x10u);
    if (in->up)     p1 &= (uint8_t)(~0x20u);
    if (in->down)   p1 &= (uint8_t)(~0x40u);
    if (in->jump)   p1 &= (uint8_t)(~0x80u);

    uint8_t p2 = 0xFFu;
    if (in->start2) p2 &= (uint8_t)(~0x04u);

    g_hw.p1 = p1;
    g_hw.p2 = p2;
}

static void bm_on_vblank(Z80CPU *cpu) {
    if (g_hw.irq_mask) {
        cpu->irq_vec = 0x0038u;
        cpu->irq_pending = 1u;
    }
}

static int  bm_audio_open(void)            { return bagman_audio_open_waveout(&g_audio); }
static void bm_audio_close(void)           { bagman_audio_close_waveout(&g_audio); }
static void bm_audio_set_muted(int m)      { g_audio.muted = m ? 1 : 0; }
static int  bm_audio_is_muted(void)        { return g_audio.muted; }
static void bm_audio_clear_buffers(void)   { bagman_audio_clear_buffers(&g_audio); }
static void bm_audio_catchup(uint64_t cyc) { bagman_audio_catchup(&g_audio, cyc); }
static void bm_audio_submit(void)          { bagman_audio_submit(&g_audio); }
static void bm_audio_set_speed(double r)   { g_audio.speed_ratio = (r >= 0.85 && r <= 1.15) ? r : 1.0; }

static void bm_render_frame(const Z80CPU *cpu) {
    bagman_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *bm_get_framebuffer(void) {
    return g_video.fb;
}

static int bm_save_ppm(const char *path) {
    return bagman_video_save_ppm(&g_video, path);
}

static size_t bm_state_size(void) {
    return sizeof(BagmanStateBlob);
}

static int bm_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(BagmanStateBlob)) {
        return 0;
    }
    BagmanStateBlob *st = (BagmanStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->work_ram,  &g_last_cpu->mem[0x6000], sizeof(st->work_ram));
    memcpy(st->video_ram, &g_last_cpu->mem[0x9000], sizeof(st->video_ram));
    memcpy(st->color_ram, &g_last_cpu->mem[0x9800], sizeof(st->color_ram));
    st->hw = g_hw;
    st->hw.audio = NULL;
    bagman_audio_save(&g_audio, &st->audio);
    return 1;
}

static int bm_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                         const void *src, size_t size) {
    if (size != sizeof(BagmanStateBlob)) {
        return 0;
    }
    const BagmanStateBlob *st = (const BagmanStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(cpu->mem, g_rom_backup, sizeof(g_rom_backup));
    memcpy(&cpu->mem[0x6000], st->work_ram,  sizeof(st->work_ram));
    memcpy(&cpu->mem[0x9000], st->video_ram, sizeof(st->video_ram));
    memcpy(&cpu->mem[0x9800], st->color_ram, sizeof(st->color_ram));

    g_hw = st->hw;
    g_hw.dsw = bagman_dsw(cfg);
    g_hw.p1 = 0xFFu;
    g_hw.p2 = 0xFFu;
    bagman_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    bagman_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void bm_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("ay_w=%llu spk_trig=%llu spk_smp=%llu pal=%llu peak=%d | mmio R/W=%llu/%llu",
           (unsigned long long)g_audio.ay_writes,
           (unsigned long long)g_audio.speech_triggers,
           (unsigned long long)g_audio.tms.active_samples,
           (unsigned long long)g_hw.pal_reads,
           (int)g_audio.peak_sample,
           (unsigned long long)g_hw.mmio_reads,
           (unsigned long long)g_hw.mmio_writes);
}

static const GameDriver g_bagman_driver = {
    .id                  = "bagman",
    .title               = "Bagman (Valadon Automation)",
    .default_cfg         = "games/bagman/bagman.cfg",
    .default_rom_dir     = "rom/bagman",
    .default_missing     = "faltantes_bagman.txt",
    .default_quicksave   = "quicksave_bagman.bin",
    .default_shot        = "screenshot_bagman.ppm",
    .fb_w                = BAGMAN_FB_W,
    .fb_h                = BAGMAN_FB_H,
    .target_hz           = BAGMAN_TARGET_HZ,
    .cycles_per_frame    = BAGMAN_CYCLES_PER_FRAME,
    .state_magic         = BAGMAN_STATE_MAGIC,
    .state_version       = BAGMAN_STATE_VERSION,
    .load_roms           = bm_load_roms,
    .reset               = bm_reset,
    .apply_config        = bm_apply_config,
    .set_inputs          = bm_set_inputs,
    .on_vblank           = bm_on_vblank,
    .audio_open          = bm_audio_open,
    .audio_close         = bm_audio_close,
    .audio_set_muted     = bm_audio_set_muted,
    .audio_is_muted      = bm_audio_is_muted,
    .audio_clear_buffers = bm_audio_clear_buffers,
    .audio_catchup       = bm_audio_catchup,
    .audio_submit        = bm_audio_submit,
    .audio_set_speed     = bm_audio_set_speed,
    .render_frame        = bm_render_frame,
    .get_framebuffer     = bm_get_framebuffer,
    .save_ppm            = bm_save_ppm,
    .state_size          = bm_state_size,
    .save_state          = bm_save_state,
    .load_state          = bm_load_state,
    .print_test_stats    = bm_print_test_stats,
    .num_buttons         = 1,
    .btn1_label          = "Pick up / Drop / Cart (Button 1)",
    .has_difficulty      = 1,
};

const GameDriver *game_get_driver(void) {
    return &g_bagman_driver;
}

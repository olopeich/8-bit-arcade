#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

/* Do! Run Run timing from MAME src/mame/universal/docastle.cpp:
 *   Main/Sub Z80 = 4.000 MHz
 *   CRTC Screen  = 9.828 MHz / 2 = 4.914 MHz, HTOTAL=312, VTOTAL=264 -> 59.659 Hz
 *   4,000,000 / 59.65909 = 67,048 Z80 cycles/frame
 */
#define DORUNRUN_CYCLES_PER_FRAME 67048u
#define DORUNRUN_TARGET_HZ        (4914000.0 / (312.0 * 264.0))

#define DORUNRUN_STATE_MAGIC   0x54535244u /* "DRST" little-endian */
#define DORUNRUN_STATE_VERSION 1u

typedef struct {
    uint8_t           work_ram[0x1800];   /* 0x2000-0x37FF */
    uint8_t           sprite_ram[0x0200]; /* 0x3800-0x39FF */
    uint8_t           video_ram[0x0400];  /* 0xB000-0xB3FF */
    uint8_t           color_ram[0x0400];  /* 0xB400-0xB7FF */
    uint8_t           sub_ram[0x0800];    /* sub 0x8000-0x87FF */
    Z80CPU            sub_cpu_regs;       /* mem[] ignored on load */
    DorunrunHW        hw;                 /* sub_cpu restored from sub_cpu_regs + sub_ram */
    DorunrunAudioSave audio;
} DorunrunStateBlob;

static uint8_t       g_main_rom[0xA000];
static uint8_t       g_sub_rom[0x4000];
static DorunrunHW    g_hw;
static DorunrunVideo g_video;
static DorunrunAudio g_audio;
static Z80CPU       *g_last_cpu = NULL;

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

static void dorunrun_dips(const DkongConfig *cfg, uint8_t *out_dsw1, uint8_t *out_dsw2) {
    /* MAME INPUT_PORTS_START(dorunrun):
     *   DSW1: 0x03 Difficulty (3=Easy, 2=Medium, 1=Hard, 0=Hardest)
     *         0x04 Demo Sounds (4=On)
     *         0x08 Flip Screen (8=Off)
     *         0x10 Difficulty of EXTRA (10=Easy)
     *         0x20 Cabinet (0=Upright, 20=Cocktail)
     *         0x40 Special (40=Given)
     *         0x80 Lives (80=3, 00=5)
     *   DSW2: 0xFF = 1C/1C Coin A & B; 0xAA = 2C/1C
     */
    uint8_t d1 = 0x5Cu; /* Demo ON, Flip OFF, Extra Easy, Special Given */
    switch (cfg->difficulty) {
        case 0:  d1 |= 0x03u; break;
        case 1:  d1 |= 0x02u; break;
        case 2:  d1 |= 0x01u; break;
        default: d1 |= 0x00u; break;
    }
    if (!cfg->cabinet) {
        d1 |= 0x20u; /* Cocktail */
    }
    if (cfg->lives < 5) {
        d1 |= 0x80u; /* 3 lives */
    }
    *out_dsw1 = d1;
    *out_dsw2 = (cfg->coinage == 1) ? 0xAAu : 0xFFu;
}

static int dr_load_roms(const char *rom_dir) {
    memset(g_main_rom, 0xFF, sizeof(g_main_rom));
    if (!load_rom_chunk(rom_dir, "2764.p1",  &g_main_rom[0x0000], 0x2000) ||
        !load_rom_chunk(rom_dir, "2764.l1",  &g_main_rom[0x4000], 0x2000) ||
        !load_rom_chunk(rom_dir, "2764.k1",  &g_main_rom[0x6000], 0x2000) ||
        !load_rom_chunk(rom_dir, "2764.n1",  &g_main_rom[0x8000], 0x2000) ||
        !load_rom_chunk(rom_dir, "27128.p7", g_sub_rom,           0x4000)) {
        return 0;
    }
    if (!dorunrun_video_load_roms(&g_video, rom_dir)) {
        return 0;
    }
    dorunrun_audio_init(&g_audio);
    return 1;
}

static void dr_reset(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0000], &g_main_rom[0x0000], 0x2000);
    memcpy(&cpu->mem[0x4000], &g_main_rom[0x4000], 0x6000);
    z80_reset(cpu);
    cpu->irq_vec = 0x0038u; /* IM 1 */

    dorunrun_hw_init(&g_hw, g_sub_rom, "faltantes_dorunrun_sub.txt");
    dorunrun_dips(cfg, &g_hw.dsw1, &g_hw.dsw2);
    dorunrun_audio_reset(&g_audio, 0);
    g_hw.audio = &g_audio;
    dorunrun_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
}

static void dr_apply_config(const DkongConfig *cfg) {
    dorunrun_dips(cfg, &g_hw.dsw1, &g_hw.dsw2);
}

static void dr_set_inputs(const GameInputs *in) {
    /* MAME INPUT_PORTS_START(docastle/dorunrun): active-LOW */
    uint8_t j = 0xFFu;
    if (in->right) j &= (uint8_t)(~0x01u);
    if (in->up)    j &= (uint8_t)(~0x02u);
    if (in->left)  j &= (uint8_t)(~0x04u);
    if (in->down)  j &= (uint8_t)(~0x08u);

    uint8_t b = 0xFFu;
    if (in->jump)   b &= (uint8_t)(~0x01u);
    if (in->start1) b &= (uint8_t)(~0x08u);
    if (in->start2) b &= (uint8_t)(~0x80u);

    uint8_t sys = 0xFFu;
    if (in->coin) sys &= (uint8_t)(~0x20u);

    g_hw.joys = j;
    g_hw.buttons = b;
    g_hw.system = sys;
}

static void dr_run_frame_z80(Z80CPU *cpu, uint64_t target_cycles) {
    dorunrun_hw_run_frame(cpu, &g_hw, target_cycles);
}

static void dr_on_vblank(Z80CPU *cpu) {
    cpu->irq_vec = 0x0038u;
    cpu->irq_pending = 1u;
}

static int  dr_audio_open(void)            { return dorunrun_audio_open_waveout(&g_audio); }
static void dr_audio_close(void)           { dorunrun_audio_close_waveout(&g_audio); }
static void dr_audio_set_muted(int m)      { g_audio.muted = m ? 1 : 0; }
static int  dr_audio_is_muted(void)        { return g_audio.muted; }
static void dr_audio_clear_buffers(void)   { dorunrun_audio_clear_buffers(&g_audio); }
static void dr_audio_catchup(uint64_t cyc) { (void)cyc; dorunrun_audio_catchup(&g_audio, g_hw.sub_cpu.cycles); }
static void dr_audio_submit(void)          { dorunrun_audio_submit(&g_audio); }
static void dr_audio_set_speed(double r)   { g_audio.speed_ratio = (r >= 0.85 && r <= 1.15) ? r : 1.0; }

static void dr_render_frame(const Z80CPU *cpu) {
    dorunrun_video_render_frame(&g_video, cpu, &g_hw);
}

static const uint32_t *dr_get_framebuffer(void) {
    return g_video.fb;
}

static int dr_save_ppm(const char *path) {
    return dorunrun_video_save_ppm(&g_video, path);
}

static size_t dr_state_size(void) {
    return sizeof(DorunrunStateBlob);
}

static int dr_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(DorunrunStateBlob)) {
        return 0;
    }
    DorunrunStateBlob *st = (DorunrunStateBlob *)dst;
    memset(st, 0, sizeof(*st));
    memcpy(st->work_ram,   &g_last_cpu->mem[0x2000], sizeof(st->work_ram));
    memcpy(st->sprite_ram, &g_last_cpu->mem[0x3800], sizeof(st->sprite_ram));
    memcpy(st->video_ram,  &g_last_cpu->mem[0xB000], sizeof(st->video_ram));
    memcpy(st->color_ram,  &g_last_cpu->mem[0xB400], sizeof(st->color_ram));
    memcpy(st->sub_ram,    &g_hw.sub_cpu.mem[0x8000], sizeof(st->sub_ram));
    st->sub_cpu_regs = g_hw.sub_cpu;
    memset(st->sub_cpu_regs.mem, 0, sizeof(st->sub_cpu_regs.mem));
    st->sub_cpu_regs.hw_read = NULL;
    st->sub_cpu_regs.hw_write = NULL;
    st->sub_cpu_regs.port_read = NULL;
    st->sub_cpu_regs.port_write = NULL;
    st->sub_cpu_regs.ram_exec = NULL;
    st->sub_cpu_regs.user = NULL;
    st->sub_cpu_regs.missing_path = NULL;
    st->hw = g_hw;
    memset(st->hw.sub_cpu.mem, 0, sizeof(st->hw.sub_cpu.mem));
    st->hw.audio = NULL;
    dorunrun_audio_save(&g_audio, &st->audio);
    return 1;
}

static int dr_load_state(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                         const void *src, size_t size) {
    if (size != sizeof(DorunrunStateBlob)) {
        return 0;
    }
    const DorunrunStateBlob *st = (const DorunrunStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    memcpy(&cpu->mem[0x0000], &g_main_rom[0x0000], 0x2000);
    memcpy(&cpu->mem[0x4000], &g_main_rom[0x4000], 0x6000);
    memcpy(&cpu->mem[0x2000], st->work_ram,   sizeof(st->work_ram));
    memcpy(&cpu->mem[0x3800], st->sprite_ram, sizeof(st->sprite_ram));
    memcpy(&cpu->mem[0xB000], st->video_ram,  sizeof(st->video_ram));
    memcpy(&cpu->mem[0xB400], st->color_ram,  sizeof(st->color_ram));

    g_hw = st->hw;
    g_hw.sub_cpu = st->sub_cpu_regs;
    memset(g_hw.sub_cpu.mem, 0, sizeof(g_hw.sub_cpu.mem));
    memcpy(g_hw.sub_cpu.mem, g_sub_rom, 0x4000);
    memcpy(&g_hw.sub_cpu.mem[0x8000], st->sub_ram, sizeof(st->sub_ram));
    g_hw.sub_cpu.missing_path = "faltantes_dorunrun_sub.txt";
    g_hw.sub_cpu.stop = 0u;
    g_hw.sub_cpu.missing_hit = 0u;
    dorunrun_dips(cfg, &g_hw.dsw1, &g_hw.dsw2);
    g_hw.joys = 0xFFu;
    g_hw.buttons = 0xFFu;
    g_hw.system = 0xFFu;
    dorunrun_audio_restore(&g_audio, &st->audio);
    g_hw.audio = &g_audio;
    dorunrun_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void dr_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("sub_nmi=%llu sub_irq=%llu hs_w/r=%llu/%llu tms=%llu sn=%llu/%llu/%llu/%llu peak=%d",
           (unsigned long long)g_hw.sub_nmi_count,
           (unsigned long long)g_hw.sub_irq_count,
           (unsigned long long)g_hw.handshake_w,
           (unsigned long long)g_hw.handshake_r,
           (unsigned long long)g_hw.tms_reads,
           (unsigned long long)g_audio.sn_writes[0],
           (unsigned long long)g_audio.sn_writes[1],
           (unsigned long long)g_audio.sn_writes[2],
           (unsigned long long)g_audio.sn_writes[3],
           (int)g_audio.peak_sample);
}

static const GameDriver g_dorunrun_driver = {
    .id                  = "dorunrun",
    .title               = "Do! Run Run (Universal)",
    .default_cfg         = "games/dorunrun/dorunrun.cfg",
    .default_rom_dir     = "rom/dorunrun",
    .default_missing     = "faltantes_dorunrun.txt",
    .default_quicksave   = "quicksave_dorunrun.bin",
    .default_shot        = "screenshot_dorunrun.ppm",
    .fb_w                = DORUNRUN_FB_W,
    .fb_h                = DORUNRUN_FB_H,
    .target_hz           = DORUNRUN_TARGET_HZ,
    .cycles_per_frame    = DORUNRUN_CYCLES_PER_FRAME,
    .state_magic         = DORUNRUN_STATE_MAGIC,
    .state_version       = DORUNRUN_STATE_VERSION,
    .load_roms           = dr_load_roms,
    .reset               = dr_reset,
    .apply_config        = dr_apply_config,
    .set_inputs          = dr_set_inputs,
    .on_vblank           = dr_on_vblank,
    .run_frame_z80       = dr_run_frame_z80,
    .audio_open          = dr_audio_open,
    .audio_close         = dr_audio_close,
    .audio_set_muted     = dr_audio_set_muted,
    .audio_is_muted      = dr_audio_is_muted,
    .audio_clear_buffers = dr_audio_clear_buffers,
    .audio_catchup       = dr_audio_catchup,
    .audio_submit        = dr_audio_submit,
    .audio_set_speed     = dr_audio_set_speed,
    .render_frame        = dr_render_frame,
    .get_framebuffer     = dr_get_framebuffer,
    .save_ppm            = dr_save_ppm,
    .state_size          = dr_state_size,
    .save_state          = dr_save_state,
    .load_state          = dr_load_state,
    .print_test_stats    = dr_print_test_stats,
    .num_buttons         = 1,
    .btn1_label          = "Throw Ball (Button 1)",
    .has_difficulty      = 1,
};

const GameDriver *game_get_driver(void) {
    return &g_dorunrun_driver;
}

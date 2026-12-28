#include <stdio.h>
#include <string.h>

#include "game_api.h"
#include "hw.h"
#include "video.h"
#include "audio.h"

#define CRIMFGHT_STATE_MAGIC   0x54534643u /* "CFST" little-endian */
#define CRIMFGHT_STATE_VERSION 3u

typedef struct {
    uint8_t           ram[0x2000]; /* 0x0000..0x1FFF */
    CrimfghtHWState   hw;
    K052109State      k052109;
    K051960State      k051960;
    CrimfghtAudioSave audio;
} CrimfghtStateBlob;

static uint8_t       g_prg_rom[0x20000]; /* 128 KB 821r02.f24 */
static CrimfghtHW    g_hw;
static CrimfghtVideo g_video;
static CrimfghtAudio g_audio;
static M6809CPU     *g_last_cpu = NULL;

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

static uint8_t cf_dsw1_from_cfg(const DkongConfig *cfg) {
    /* Active-LOW Coin A (low nibble): 0xF=1C/1C, 0x8=2C/1C, 0x5=3C/1C, 0x2=4C/1C, 0xE=1C/2C, 0xD=1C/3C, 0xC=1C/4C, 0x0=Free */
    uint8_t coin = 0x0Fu;
    if (cfg) {
        switch (cfg->coinage) {
            case 0: coin = 0x0Fu; break;
            case 1: coin = 0x08u; break;
            case 2: coin = 0x05u; break;
            case 3: coin = 0x02u; break;
            case 4: coin = 0x00u; break;
            case 5: coin = 0x0Eu; break;
            case 6: coin = 0x0Du; break;
            case 7: coin = 0x0Cu; break;
            default: coin = 0x0Fu; break;
        }
    }
    return (uint8_t)(0xF0u | coin);
}

static uint8_t cf_dsw2_from_cfg(const DkongConfig *cfg) {
    /* Active-LOW:
     *   bits 0..1: Lives (3=1, 2=2, 1=3, 0=4)
     *   bits 5..6: Difficulty (0x60=Easy, 0x40=Normal, 0x20=Difficult, 0x00=Very Difficult)
     *   bit 7: Demo Sounds (0=On, 0x80=Off)
     */
    uint8_t lives = 0x01u;
    uint8_t diff  = 0x40u;
    if (cfg) {
        if      (cfg->lives <= 1) lives = 0x03u;
        else if (cfg->lives == 2) lives = 0x02u;
        else if (cfg->lives == 3) lives = 0x01u;
        else                      lives = 0x00u;

        switch (cfg->difficulty) {
            case 0: diff = 0x60u; break;
            case 1: diff = 0x40u; break;
            case 2: diff = 0x20u; break;
            case 3: diff = 0x00u; break;
            default: diff = 0x40u; break;
        }
    }
    return (uint8_t)(0x1Cu | lives | diff); /* bit7=0 => Demo Sounds ON */
}

static int cf_load_roms(const char *rom_dir) {
    if (!load_exact(rom_dir, "821r02.f24", g_prg_rom, sizeof(g_prg_rom))) return 0;
    if (!crimfght_video_load_roms(&g_video, rom_dir)) return 0;
    memset(&g_audio, 0, sizeof(g_audio));
    crimfght_audio_bind(&g_audio);
    g_audio.enabled     = 1;
    g_audio.muted       = 0;
    g_audio.speed_ratio = 1.0;
    return crimfght_audio_load_roms(&g_audio, rom_dir);
}

static void cf_apply_config(const DkongConfig *cfg) {
    g_hw.dsw1 = cf_dsw1_from_cfg(cfg);
    g_hw.dsw2 = cf_dsw2_from_cfg(cfg);
}

static void cf_reset_m6809(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path) {
    g_last_cpu = cpu;
    memset(cpu, 0, sizeof(*cpu));
    memcpy(&cpu->mem[0x6000], &g_prg_rom[0x00000], 0x2000u); /* bank 0 */
    memcpy(&cpu->mem[0x8000], &g_prg_rom[0x18000], 0x8000u); /* fixed */

    crimfght_video_reset(&g_video);
    crimfght_audio_bind(&g_audio);
    crimfght_audio_reset(&g_audio);
    crimfght_hw_reset(&g_hw);
    g_hw.prg_rom = g_prg_rom;
    g_hw.video   = &g_video;
    g_hw.audio   = &g_audio;
    cf_apply_config(cfg);
    crimfght_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    m6809_reset(cpu);
}

static void cf_set_inputs(const GameInputs *in) {
    /* Active-LOW inputs */
    uint8_t sys = 0xFFu;
    if (in->coin) sys &= (uint8_t)~0x01u;

    /* KONAMI8_B123_START(1): L=01, R=02, U=04, D=08, B1=10, B2=20, B3=40, Start=80 */
    uint8_t p1 = 0xFFu;
    if (in->left)    p1 &= (uint8_t)~0x01u;
    if (in->right)   p1 &= (uint8_t)~0x02u;
    if (in->up)      p1 &= (uint8_t)~0x04u;
    if (in->down)    p1 &= (uint8_t)~0x08u;
    if (in->jump)    p1 &= (uint8_t)~0x10u; /* Punch */
    if (in->button2) p1 &= (uint8_t)~0x20u; /* Kick */
    if (in->button3) p1 &= (uint8_t)~0x40u; /* Jump */
    if (in->start1)  p1 &= (uint8_t)~0x80u;

    uint8_t p2 = 0xFFu;
    if (in->start2)  p2 &= (uint8_t)~0x80u;

    g_hw.in_system = sys;
    g_hw.in_p1     = p1;
    g_hw.in_p2     = p2;
}

static void cf_run_frame_m6809(M6809CPU *cpu, uint64_t target_cycles) {
    crimfght_hw_run_frame(cpu, &g_hw, target_cycles);
}

static void cf_on_vblank_m6809(M6809CPU *cpu) {
    (void)cpu; /* Handled inside crimfght_hw_run_frame */
}

static void cf_render_frame_m6809(const M6809CPU *cpu) {
    (void)cpu;
    crimfght_video_render(&g_video, g_hw.state.palram);
}

static const uint32_t *cf_get_framebuffer(void) {
    return g_video.fb;
}

static int cf_save_ppm(const char *path) {
    return crimfght_video_save_ppm(&g_video, path);
}

static size_t cf_state_size(void) {
    return sizeof(CrimfghtStateBlob);
}

static int cf_save_state(void *dst, size_t cap) {
    if (!g_last_cpu || cap < sizeof(CrimfghtStateBlob)) return 0;
    CrimfghtStateBlob *st = (CrimfghtStateBlob *)dst;
    memcpy(st->ram, &g_last_cpu->mem[0x0000], sizeof(st->ram));
    g_hw.state.rom_bank = (uint8_t)(g_last_cpu->rom_bank & 0x0Fu);
    st->hw      = g_hw.state;
    st->k052109 = g_video.k052109.st;
    st->k051960 = g_video.k051960.st;
    crimfght_audio_save(&g_audio, &st->audio);
    return 1;
}

static int cf_load_state_m6809(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                               const void *src, size_t size) {
    if (size != sizeof(CrimfghtStateBlob)) return 0;
    const CrimfghtStateBlob *st = (const CrimfghtStateBlob *)src;
    g_last_cpu = cpu;
    memset(cpu->mem, 0, sizeof(cpu->mem));
    uint8_t bank = (uint8_t)(st->hw.rom_bank & 0x0Fu);
    cpu->rom_bank = bank;
    memcpy(&cpu->mem[0x0000], st->ram, sizeof(st->ram));
    memcpy(&cpu->mem[0x6000], &g_prg_rom[(uint32_t)bank * 0x2000u], 0x2000u);
    memcpy(&cpu->mem[0x8000], &g_prg_rom[0x18000], 0x8000u);

    g_hw.state         = st->hw;
    g_video.k052109.st = st->k052109;
    g_video.k052109.st.rmrd_line = st->hw.rmrd;
    g_video.k051960.st = st->k051960;
    g_hw.prg_rom       = g_prg_rom;
    g_hw.video         = &g_video;
    g_hw.audio         = &g_audio;
    g_hw.in_system     = 0xFFu;
    g_hw.in_p1         = 0xFFu;
    g_hw.in_p2         = 0xFFu;
    crimfght_audio_bind(&g_audio);
    crimfght_audio_restore(&g_audio, &st->audio);
    cf_apply_config(cfg);
    crimfght_hw_attach(cpu, &g_hw);
    cpu->missing_path = missing_path;
    return 1;
}

static void cf_print_test_stats(uint64_t frames, double elapsed) {
    (void)frames;
    (void)elapsed;
    printf("irq=%llu bk=%llu snd_cmd=%llu | snd_irq=%llu snd_pc=0x%04X ym_wr=%llu ym_ko=%llu pcm_wr=%llu pcm_ko=%llu snd_miss=%llu peak=%d",
           (unsigned long long)g_hw.irq_count,
           (unsigned long long)g_hw.bank_switches,
           (unsigned long long)g_hw.snd_cmds,
           (unsigned long long)g_audio.snd_irqs,
           (unsigned)g_audio.snd_cpu.pc,
           (unsigned long long)g_audio.ym.reg_writes,
           (unsigned long long)g_audio.ym.key_ons,
           (unsigned long long)g_audio.pcm.reg_writes,
           (unsigned long long)g_audio.pcm.key_ons,
           (unsigned long long)g_audio.snd_missing,
           (int)g_audio.peak_sample);
}

static const GameDriver g_crimfght_driver = {
    .id                  = "crimfght",
    .title               = "Crime Fighters (World 2P)",
    .default_cfg         = "games/crimfght/crimfght.cfg",
    .default_rom_dir     = "rom/crimfght",
    .default_missing     = "faltantes_crimfght.txt",
    .default_quicksave   = "quicksave_crimfght.bin",
    .default_shot        = "screenshot_crimfght.ppm",
    .fb_w                = CRIMFGHT_FB_W,
    .fb_h                = CRIMFGHT_FB_H,
    .target_hz           = CRIMFGHT_TARGET_HZ,
    .cycles_per_frame    = CRIMFGHT_CYCLES_PER_FRAME,
    .state_magic         = CRIMFGHT_STATE_MAGIC,
    .state_version       = CRIMFGHT_STATE_VERSION,
    .load_roms           = cf_load_roms,
    .apply_config        = cf_apply_config,
    .set_inputs          = cf_set_inputs,
    .audio_open          = crimfght_audio_open,
    .audio_close         = crimfght_audio_close,
    .audio_set_muted     = crimfght_audio_set_muted,
    .audio_is_muted      = crimfght_audio_is_muted,
    .audio_clear_buffers = crimfght_audio_clear_buffers,
    .audio_catchup       = crimfght_audio_catchup,
    .audio_submit        = crimfght_audio_submit,
    .audio_set_speed     = crimfght_audio_set_speed,
    .get_framebuffer     = cf_get_framebuffer,
    .save_ppm            = cf_save_ppm,
    .state_size          = cf_state_size,
    .save_state          = cf_save_state,
    .print_test_stats    = cf_print_test_stats,
    .num_buttons         = 3,
    .btn1_label          = "Punch",
    .btn2_label          = "Kick",
    .btn3_label          = "Jump",
    .has_difficulty      = 1,
    .reset_m6809         = cf_reset_m6809,
    .run_frame_m6809     = cf_run_frame_m6809,
    .on_vblank_m6809     = cf_on_vblank_m6809,
    .render_frame_m6809  = cf_render_frame_m6809,
    .load_state_m6809    = cf_load_state_m6809,
};

const GameDriver *game_get_driver(void) {
    return &g_crimfght_driver;
}

#ifndef ARCADE_GAME_API_H
#define ARCADE_GAME_API_H

#include <stddef.h>
#include <stdint.h>

#include "cpurt.h"
#include "m6809rt.h"
#include "m6502rt.h"
#include "s2650rt.h"
#include "config.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t right;
    uint8_t left;
    uint8_t up;
    uint8_t down;
    uint8_t jump;
    uint8_t coin;
    uint8_t start1;
    uint8_t start2;
    uint8_t button2;
    uint8_t button3;
    uint8_t r_right;
    uint8_t r_left;
    uint8_t r_up;
    uint8_t r_down;
} GameInputs;

typedef struct GameDriver {
    const char *id;                /* e.g. "dkong", "ckong" */
    const char *title;             /* Window title & config header */
    const char *default_cfg;       /* e.g. "dkong.cfg" */
    const char *default_rom_dir;   /* e.g. "rom/dkong" */
    const char *default_missing;   /* e.g. "faltantes_dkong.txt" */
    const char *default_quicksave; /* e.g. "quicksave_dkong.bin" */
    const char *default_shot;      /* e.g. "screenshot_dkong.ppm" */

    int      fb_w;
    int      fb_h;
    double   target_hz;
    uint32_t cycles_per_frame;
    uint32_t state_magic;
    uint32_t state_version;

    /* Lifecycle & configuration */
    int  (*load_roms)(const char *rom_dir);
    void (*reset)(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path);
    void (*apply_config)(const DkongConfig *cfg);

    /* Per-frame execution hooks */
    void (*set_inputs)(const GameInputs *in);
    void (*on_vblank)(Z80CPU *cpu);

    /* Audio hooks */
    int  (*audio_open)(void);
    void (*audio_close)(void);
    void (*audio_set_muted)(int muted);
    int  (*audio_is_muted)(void);
    void (*audio_clear_buffers)(void);
    void (*audio_catchup)(uint64_t cpu_cycles);
    void (*audio_submit)(void);
    void (*audio_set_speed)(double speed_ratio);

    /* Video hooks */
    void            (*render_frame)(const Z80CPU *cpu);
    const uint32_t *(*get_framebuffer)(void);
    int             (*save_ppm)(const char *path);

    /* Save-state blob (game RAM + HW + audio) */
    size_t (*state_size)(void);
    int    (*save_state)(void *dst, size_t cap);
    int    (*load_state)(Z80CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                         const void *src, size_t size);

    /* Optional diagnostic summary printed by --test-frames */
    void (*print_test_stats)(uint64_t frames, double elapsed);

    /* Optional metadata for 2-button & difficulty-switch games */
    int         num_buttons;    /* 0 or 1 => 1 action button; 2 => 2 buttons */
    const char *btn1_label;
    const char *btn2_label;
    const char *btn3_label;
    int         has_difficulty;
    int         has_overclock;
    int         twin_stick;

    /* Optional Motorola 6809 CPU hooks (used when linked with cpu_host_m6809.c) */
    void (*reset_m6809)(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path);
    void (*on_vblank_m6809)(M6809CPU *cpu);
    void (*render_frame_m6809)(const M6809CPU *cpu);
    int  (*load_state_m6809)(M6809CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                             const void *src, size_t size);

    /* Optional custom Z80 frame-stepping hook (e.g. scanline-sliced NMI/IRQ timers) */
    void (*run_frame_z80)(Z80CPU *cpu, uint64_t target_cycles);

    /* Optional custom MC6809 frame-stepping hook (e.g. scanline-sliced NMI/FIRQ/sub-CPU) */
    void (*run_frame_m6809)(M6809CPU *cpu, uint64_t target_cycles);

    /* Optional MOS 6502 / RP2A03 CPU hooks (used when linked with cpu_host_m6502.c) */
    void (*reset_m6502)(M6502CPU *cpu, const DkongConfig *cfg, const char *missing_path);
    void (*on_vblank_m6502)(M6502CPU *cpu);
    void (*render_frame_m6502)(const M6502CPU *cpu);
    int  (*load_state_m6502)(M6502CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                             const void *src, size_t size);
    void (*run_frame_m6502)(M6502CPU *cpu, uint64_t target_cycles);

    /* Optional Signetics 2650 CPU hooks (used when linked with cpu_host_s2650.c) */
    void (*reset_s2650)(S2650CPU *cpu, const DkongConfig *cfg, const char *missing_path);
    void (*on_vblank_s2650)(S2650CPU *cpu);
    void (*render_frame_s2650)(const S2650CPU *cpu);
    int  (*load_state_s2650)(S2650CPU *cpu, const DkongConfig *cfg, const char *missing_path,
                             const void *src, size_t size);
    void (*run_frame_s2650)(S2650CPU *cpu, uint64_t target_cycles);
} GameDriver;

/* Implemented by each game module (games/<id>/game_<id>.c) */
const GameDriver *game_get_driver(void);

#ifdef __cplusplus
}
#endif

#endif /* ARCADE_GAME_API_H */

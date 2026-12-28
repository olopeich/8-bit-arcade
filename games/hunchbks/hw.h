#ifndef HUNCHBKS_HW_H
#define HUNCHBKS_HW_H

#include <stdint.h>

#include "config.h"
#include "game_api.h"
#include "s2650rt.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Scramble/Hunchback main-board hardware state (BSD-3-Clause).
 * Reference specification: MAME src/mame/galaxian/scramble.cpp & scramble_m.cpp.
 *   Main S2650: 18,432,000 / 6 = 3,072,000 Hz
 *   Refresh:    16000 / 132 / 2 = 60.6060606 Hz -> 50,688 cycles/frame
 *   VBlank:     2500 us -> 7,680 cycles
 */

#define HUNCHBKS_FPS           (16000.0 / 132.0 / 2.0)
#define HUNCHBKS_CYC_PER_FRAME 50688u
#define HUNCHBKS_VBLANK_CYC    7680u

struct HunchbksAudio;

typedef struct HunchbksHW {
    /* ROM regions */
    uint8_t main_rom[0x8000];
    uint8_t gfx1[0x1000];
    uint8_t prom[0x0020];

    /* Video & work RAM (mirrored across 0x1000/0x3000/0x5000/0x7000) */
    uint8_t videoram[0x0400];      /* 0x1800..0x1BFF */
    uint8_t attributesram[0x0040]; /* 0x1400..0x143F */
    uint8_t spriteram[0x0020];     /* 0x1440..0x145F */
    uint8_t bulletsram[0x0020];    /* 0x1460..0x147F */
    uint8_t ram_1480[0x0080];      /* 0x1480..0x14FF */
    uint8_t work_ram[0x0400];      /* 0x1C00..0x1FFF */

    /* Video control & VBlank state */
    uint8_t flip_x;
    uint8_t flip_y;
    uint8_t in_vblank;

    /* Inputs & DIP switches (active-low) */
    uint8_t in0;
    uint8_t in1;
    uint8_t in2;
    uint8_t dsw_in1;
    uint8_t dsw_in2;
    uint8_t coin_prev;
    uint8_t coin_pulse;

    /* PPI 8255 latches */
    uint8_t ppi0_ctrl;
    uint8_t ppi1_a;
    uint8_t ppi1_b;
    uint8_t ppi1_c;
    uint8_t ppi1_ctrl;

    /* Audio bridge (not saved in state blob) */
    struct HunchbksAudio *audio;

    /* Diagnostics */
    uint64_t irq_count;
    uint64_t audio_cmds;
} HunchbksHW;

int  hunchbks_load_roms(HunchbksHW *hw, const char *rom_dir);
void hunchbks_hw_reset(HunchbksHW *hw, S2650CPU *cpu, const DkongConfig *cfg,
                       const char *missing_path);
void hunchbks_hw_rebind(HunchbksHW *hw, S2650CPU *cpu, const char *missing_path);
void hunchbks_hw_apply_config(HunchbksHW *hw, const DkongConfig *cfg);
void hunchbks_hw_set_inputs(HunchbksHW *hw, const GameInputs *in);

#ifdef __cplusplus
}
#endif

#endif /* HUNCHBKS_HW_H */

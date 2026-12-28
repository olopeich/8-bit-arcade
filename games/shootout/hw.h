#ifndef SHOOTOUT_HW_H
#define SHOOTOUT_HW_H

#include <stdint.h>

#include "m6502rt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Shoot Out (US, Data East DE-0219, 1985) hardware state.
 * Note: audio pointer and bank pointers are rebound on reset/load_state.
 */
typedef struct ShootoutHW {
    /* Input ports */
    uint8_t  p1;          /* active-LOW: R,L,U,D,B1,B2,S1,S2 */
    uint8_t  p2;          /* bits 0..5 active-LOW, bits 6..7 COIN2/COIN1 active-HIGH */
    uint8_t  dsw1;
    uint8_t  dsw2;        /* bits 0..5 DIPs; bit 6 = 0; bit 7 = active-LOW VBlank */

    /* Banking, display & coin counter */
    uint8_t  cur_bank;
    uint8_t  flip_screen;
    uint8_t  ccnt_old_val;
    uint8_t  in_vblank;
    uint8_t  coin_line;

    /* Per-frame timing */
    uint64_t frame_start_cyc;
    uint64_t frame_num;

    /* Diagnostics */
    uint64_t bank_switches;
    uint64_t snd_cmds;
    uint64_t vblank_polls;
    uint64_t coin_pulses;

    /* Non-owning links */
    const uint8_t *banks;     /* 3 x 16 KB (48 KB: cu02.c3[0..32K] + cu01.c1[0..16K]) */
    ShootoutAudio *audio;
} ShootoutHW;

void shootout_hw_init(ShootoutHW *hw);
void shootout_hw_attach(M6502CPU *cpu, ShootoutHW *hw);
void shootout_hw_apply_bank(M6502CPU *cpu, ShootoutHW *hw, uint8_t bank);
void shootout_hw_update_coin_nmi(M6502CPU *cpu, ShootoutHW *hw, int coin_pressed);
void shootout_hw_run_frame(M6502CPU *cpu, ShootoutHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* SHOOTOUT_HW_H */

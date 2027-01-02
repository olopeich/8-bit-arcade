#ifndef SCRAMBLE_HW_H
#define SCRAMBLE_HW_H

#include <stdint.h>
#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t  irq_enable;
    uint8_t  bg_enable;
    uint8_t  stars_enable;
    uint8_t  flip_x;
    uint8_t  flip_y;

    uint8_t  ppi0_ctrl;
    uint8_t  ppi1_ctrl;
    uint8_t  ppi1_pa;
    uint8_t  ppi1_pb;

    /* PAL 6J protection (theend_protection_r/w) */
    uint16_t prot_state;
    uint8_t  prot_result;

    /* Active-low inputs & DIP switches */
    uint8_t  in0;
    uint8_t  in1;
    uint8_t  in2;
    uint8_t  dsw_lives;
    uint8_t  dsw_in2;

    uint8_t  coin_prev;
    uint8_t  coin_pulse;

    /* Diagnostics */
    uint64_t main_nmis;
    uint64_t snd_cmds;

    /* Runtime pointer (not serialized) */
    ScrambleAudio *audio;
} ScrambleHW;

void scramble_hw_init(ScrambleHW *hw);
void scramble_hw_attach(Z80CPU *cpu, ScrambleHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* SCRAMBLE_HW_H */

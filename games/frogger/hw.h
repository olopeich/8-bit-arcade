#ifndef FROGGER_HW_H
#define FROGGER_HW_H

#include <stdint.h>
#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t irq_enable;
    uint8_t flip_x;
    uint8_t flip_y;

    uint8_t ppi0_ctrl;
    uint8_t ppi1_ctrl;
    uint8_t ppi1_pa;
    uint8_t ppi1_pb;

    /* Active-low inputs & DIP switches */
    uint8_t in0;
    uint8_t in1;
    uint8_t in2;
    uint8_t in3;
    uint8_t dsw_lives;
    uint8_t dsw_in2;

    uint8_t coin_prev;
    uint8_t coin_pulse;

    /* Diagnostics */
    uint64_t main_nmis;
    uint64_t snd_cmds;

    /* Runtime pointer (not serialized) */
    FroggerAudio *audio;
} FroggerHW;

void frogger_hw_init(FroggerHW *hw);
void frogger_hw_attach(Z80CPU *cpu, FroggerHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* FROGGER_HW_H */

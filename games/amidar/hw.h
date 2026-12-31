#ifndef AMIDAR_HW_H
#define AMIDAR_HW_H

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
    uint8_t bg_red;
    uint8_t bg_green;
    uint8_t bg_blue;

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
    uint8_t dsw_in3;

    uint8_t coin_prev;
    uint8_t coin_pulse;

    /* Diagnostics */
    uint64_t main_nmis;
    uint64_t snd_cmds;

    /* Runtime pointer (not serialized) */
    AmidarAudio *audio;
} AmidarHW;

void amidar_hw_init(AmidarHW *hw);
void amidar_hw_attach(Z80CPU *cpu, AmidarHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* AMIDAR_HW_H */

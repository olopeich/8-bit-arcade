#ifndef VIGILANT_HW_H
#define VIGILANT_HW_H

#include <stdint.h>
#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t  rom_bank;

    /* Video registers */
    uint8_t  horiz_scroll_low;
    uint16_t horiz_scroll_high;
    uint8_t  rear_horiz_scroll_low;
    uint16_t rear_horiz_scroll_high;
    uint8_t  rear_color;
    uint8_t  rear_disable;
    uint8_t  out2;

    /* Active-low inputs & DIP switches */
    uint8_t  in0;
    uint8_t  in1;
    uint8_t  in2;
    uint8_t  dsw1;
    uint8_t  dsw2;
    uint8_t  coin_prev;
    uint8_t  coin_pulse;

    /* Diagnostics */
    uint64_t main_irqs;
    uint64_t snd_cmds;
    uint64_t bank_switches;

    /* Runtime pointers (not serialized) */
    const uint8_t *maindata;
    VigilantAudio *audio;
} VigilantHW;

void vigilant_hw_init(VigilantHW *hw);
void vigilant_hw_attach(Z80CPU *cpu, VigilantHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* VIGILANT_HW_H */

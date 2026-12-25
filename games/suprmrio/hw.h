#ifndef SUPRMRIO_HW_H
#define SUPRMRIO_HW_H

#include <stdint.h>
#include "m6502rt.h"
#include "ppu.h"
#include "apu.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t  input_strobe;
    uint8_t  input_latch[2];
    uint8_t  coin_counter;
    uint64_t frame_count;
} SuprmrioHWState;

typedef struct {
    SuprmrioHWState state;
    SuprmrioPPU    *ppu;
    SuprmrioApu    *apu;

    /* Active-HIGH VS. UniSystem inputs & DIP switches */
    uint8_t in0;      /* P1 joystick/buttons/Start1 */
    uint8_t in1;      /* P2 joystick/buttons/Start2 */
    uint8_t coins_in; /* Service bit2, Coin1 bit5, Coin2 bit6 */
    uint8_t dsw0;     /* Bits 0..1 -> $4016 bits 3..4; bits 2..7 -> $4017 bits 2..7 */
} SuprmrioHW;

void suprmrio_hw_reset(SuprmrioHW *hw);
void suprmrio_hw_attach(M6502CPU *cpu, SuprmrioHW *hw);
void suprmrio_hw_run_frame(M6502CPU *cpu, SuprmrioHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* SUPRMRIO_HW_H */

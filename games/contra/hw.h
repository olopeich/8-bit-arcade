#ifndef CONTRA_HW_H
#define CONTRA_HW_H

#include <stdint.h>
#include "m6809rt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t  k007121_ctrl[2][8];
    uint8_t  k007121_scroll[2][0x40];
    uint8_t  sprite_buf[2][0x800]; /* Latched at scanline 240 VBlank */

    /* Konami 007452 multiplier/divider state */
    uint8_t  math_regs[6];
    uint16_t mul_result;
    uint16_t div_quotient;
    uint16_t div_remainder;

    uint8_t  rom_bank;

    /* Diagnostics */
    uint64_t irq_count;
    uint64_t frame_count;
    uint64_t coin_counter_writes;
} ContraHWState;

typedef struct {
    ContraHWState  state;
    const uint8_t *main_rom; /* 128 KB (16 x 8 KB banks; top 32 KB also fixed at 0x8000) */
    ContraAudio   *audio;

    /* Active-LOW input ports & DIP switches */
    uint8_t system_in;
    uint8_t p1_in;
    uint8_t p2_in;
    uint8_t dsw1;
    uint8_t dsw2;
    uint8_t dsw3;
} ContraHW;

void contra_hw_reset(ContraHW *hw);
void contra_hw_set_bank(M6809CPU *cpu, ContraHW *hw, uint8_t bank);
void contra_hw_attach(M6809CPU *cpu, ContraHW *hw);
void contra_hw_run_frame(M6809CPU *cpu, ContraHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* CONTRA_HW_H */

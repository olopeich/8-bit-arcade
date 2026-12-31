#ifndef POPEYE_HW_H
#define POPEYE_HW_H

#include <stdint.h>
#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t background_ram[0x1000];
    uint8_t sprite_ram[0x280];
    uint8_t background_scroll[3];
    uint8_t palette_bank;

    /* Protection shifter device at 0xE000..0xE001 */
    uint8_t prot0;
    uint8_t prot1;
    uint8_t prot_shift;

    /* Active-high inputs & DIP switches */
    uint8_t p1;
    uint8_t p2;
    uint8_t sys;
    uint8_t dsw0;
    uint8_t dsw1;
    uint8_t dswbit;
    uint8_t flip_screen;
    uint8_t field;

    uint8_t coin_prev;
    uint8_t coin_pulse;

    /* Diagnostics */
    uint64_t vblanks;
    uint64_t nmis;
    uint64_t ram_exec_hits;

    /* Runtime pointer (not serialized) */
    PopeyeAudio *audio;
} PopeyeHW;

void popeye_decrypt_rom(const uint8_t *raw, uint8_t *out, uint32_t len);
void popeye_hw_init(PopeyeHW *hw);
void popeye_hw_attach(Z80CPU *cpu, PopeyeHW *hw);
void popeye_hw_attach_ay_ports(PopeyeHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* POPEYE_HW_H */

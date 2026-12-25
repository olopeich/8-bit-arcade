#ifndef MIKIE_HW_H
#define MIKIE_HW_H

#include <stdint.h>
#include "m6809rt.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MikieAudio;

typedef struct {
    uint8_t  palettebank;
    uint8_t  flip_screen;
    uint8_t  irq_mask;
    uint8_t  sound_irq_latch;
    uint8_t  coin_counter[2];
    uint64_t irq_count;
    uint64_t sound_cmd_count;
    uint64_t sound_irq_count;
} MikieHWState;

typedef struct {
    MikieHWState       state;
    uint8_t            system_in;
    uint8_t            p1_in;
    uint8_t            p2_in;
    uint8_t            dsw1;
    uint8_t            dsw2;
    uint8_t            dsw3;
    struct MikieAudio *audio;
} MikieHW;

void    mikie_hw_reset(MikieHW *hw);
void    mikie_hw_attach(M6809CPU *cpu, MikieHW *hw);
uint8_t mikie_hw_read(M6809CPU *cpu, uint16_t addr);
void    mikie_hw_write(M6809CPU *cpu, uint16_t addr, uint8_t val);
void    mikie_hw_on_vblank(M6809CPU *cpu, MikieHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* MIKIE_HW_H */

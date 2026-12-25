#ifndef BAGMAN_HW_H
#define BAGMAN_HW_H

#include <stdint.h>
#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

struct BagmanAudio;

typedef struct {
    /* 74LS259 main latch @ 0xA000-0xA007 */
    uint8_t  main_latch[8];
    uint8_t  irq_mask;
    uint8_t  flip_x;
    uint8_t  flip_y;
    uint8_t  coin_counter;

    /* Clean-room PAL16R6 56-state counter (0..54 -> 63 -> 0) */
    uint8_t  pal_state;

    /* Active-LOW inputs (connected to AY-3-8910 Port A / Port B) & DIP switches */
    uint8_t  p1;
    uint8_t  p2;
    uint8_t  dsw;

    /* Diagnostics */
    uint64_t mmio_reads;
    uint64_t mmio_writes;
    uint64_t port_reads;
    uint64_t port_writes;
    uint64_t pal_reads;

    /* Runtime audio pointer (saved/restored as NULL and re-attached) */
    struct BagmanAudio *audio;
} BagmanHW;

void bagman_hw_init(BagmanHW *hw);
void bagman_hw_attach(Z80CPU *cpu, BagmanHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* BAGMAN_HW_H */

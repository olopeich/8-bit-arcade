#ifndef PENGO_HW_H
#define PENGO_HW_H

#include <stdint.h>
#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

struct PengoAudio;

typedef struct {
    uint8_t spriteram2[16];  /* 0x9020..0x902F write-only X/Y pairs */

    /* 74LS259 latch at 0x9040..0x9047 */
    uint8_t irq_mask;        /* 0x9040 bit 0 */
    uint8_t sound_enable;    /* 0x9041 bit 0 */
    uint8_t palette_bank;    /* 0x9042 bit 0 */
    uint8_t flipscreen;      /* 0x9043 bit 0 */
    uint8_t colortable_bank; /* 0x9046 bit 0 */
    uint8_t gfx_bank;        /* 0x9047 bit 0 (charbank & spritebank) */

    /* Input ports (all active-low on Pengo) */
    uint8_t in0;             /* 0x90C0..0x90FF */
    uint8_t in1;             /* 0x9080..0x90BF */
    uint8_t dsw1;            /* 0x9040..0x907F (default 0xB0) */
    uint8_t dsw2;            /* 0x9000..0x903F (default 0xCC) */

    /* Coin impulse helper (Pengo self-test requires 2..9 frame coin pulse) */
    uint8_t coin_prev;
    uint8_t coin_pulse;

    struct PengoAudio *audio;

    /* Diagnostics */
    uint64_t mmio_reads;
    uint64_t mmio_writes;
    uint64_t irq_count;
} PengoHW;

void    pengo_hw_init(PengoHW *hw);
void    pengo_hw_attach(Z80CPU *cpu, PengoHW *hw);
uint8_t pengo_hw_read(Z80CPU *c, uint16_t addr);
void    pengo_hw_write(Z80CPU *c, uint16_t addr, uint8_t val);

#ifdef __cplusplus
}
#endif

#endif /* PENGO_HW_H */

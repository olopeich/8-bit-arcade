#ifndef PACMAN_HW_H
#define PACMAN_HW_H

#include <stdint.h>
#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

struct PacmanAudio;

typedef struct {
    uint8_t spriteram2[16]; /* 0x5060..0x506F write-only X/Y pairs */

    /* 74LS259 latch at 0x5000..0x5007 */
    uint8_t irq_mask;       /* 0x5000 bit 0 */
    uint8_t irq_vector;     /* OUT (0x00), A — IM 2 vector low byte */
    uint8_t sound_enable;   /* 0x5001 bit 0 */
    uint8_t flipscreen;     /* 0x5003 bit 0 */

    /* Rising-edge coin pulse helper */
    uint8_t coin_prev;
    uint8_t coin_pulse;

    /* Input ports */
    uint8_t in0;            /* 0x5000..0x503F (active-low) */
    uint8_t in1;            /* 0x5040..0x507F (active-low) */
    uint8_t dsw1;           /* 0x5080..0x50BF */
    uint8_t dsw2;           /* 0x50C0..0x50FF (unused, 0xFF) */

    struct PacmanAudio *audio;

    /* Diagnostics */
    uint64_t mmio_reads;
    uint64_t mmio_writes;
    uint64_t port_writes;
    uint64_t irq_count;
} PacmanHW;

void    pacman_hw_init(PacmanHW *hw);
void    pacman_hw_attach(Z80CPU *cpu, PacmanHW *hw);
uint8_t pacman_hw_read(Z80CPU *c, uint16_t addr);
void    pacman_hw_write(Z80CPU *c, uint16_t addr, uint8_t val);
void    pacman_port_write(Z80CPU *c, uint16_t port, uint8_t val);

#ifdef __cplusplus
}
#endif

#endif /* PACMAN_HW_H */

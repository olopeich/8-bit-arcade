#ifndef CKONG_HW_H
#define CKONG_HW_H

#include <stdint.h>
#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /* LS259 mainlatch outputs */
    uint8_t nmi_mask;
    uint8_t flip_x;
    uint8_t flip_y;
    uint8_t sample_trigger;

    /* Inputs */
    uint8_t p1;     /* 0xA000 active-HIGH */
    uint8_t p2;     /* 0xA800 active-HIGH */
    uint8_t dsw;    /* 0xB000 DIP switches */
    uint8_t system; /* 0xB800 active-LOW (0xFF idle) */

    /* Audio pointer (re-attached after restore) */
    void *audio;

    /* Diagnostics */
    uint64_t mmio_reads;
    uint64_t mmio_writes;
    uint64_t port_reads;
    uint64_t port_writes;
} CkongHW;

void    ckong_hw_init(CkongHW *hw);
void    ckong_hw_attach(Z80CPU *cpu, CkongHW *hw);
uint8_t ckong_hw_read(Z80CPU *c, uint16_t addr);
void    ckong_hw_write(Z80CPU *c, uint16_t addr, uint8_t val);
uint8_t ckong_port_read(Z80CPU *c, uint16_t port);
void    ckong_port_write(Z80CPU *c, uint16_t port, uint8_t val);

#ifdef __cplusplus
}
#endif

#endif /* CKONG_HW_H */

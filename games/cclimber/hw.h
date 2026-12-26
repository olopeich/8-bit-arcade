#ifndef CCLIMBER_HW_H
#define CCLIMBER_HW_H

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
    uint8_t p1;     /* 0xA000 active-HIGH (twin-stick) */
    uint8_t p2;     /* 0xA800 active-HIGH */
    uint8_t dsw;    /* 0xB000 DIP switches */
    uint8_t system; /* 0xB800 active-HIGH (bit 4 = Upright) */

    /* Audio pointer (re-attached after restore) */
    void *audio;

    /* Diagnostics */
    uint64_t mmio_reads;
    uint64_t mmio_writes;
    uint64_t port_reads;
    uint64_t port_writes;
} CclimberHW;

void    cclimber_hw_init(CclimberHW *hw);
void    cclimber_hw_attach(Z80CPU *cpu, CclimberHW *hw);
uint8_t cclimber_hw_read(Z80CPU *c, uint16_t addr);
void    cclimber_hw_write(Z80CPU *c, uint16_t addr, uint8_t val);
uint8_t cclimber_port_read(Z80CPU *c, uint16_t port);
void    cclimber_port_write(Z80CPU *c, uint16_t port, uint8_t val);

#ifdef __cplusplus
}
#endif

#endif /* CCLIMBER_HW_H */

#ifndef ARCADE_M68705_H
#define ARCADE_M68705_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* MC68705P5 Condition Code bits (bits 7..5 unused; H I N Z C in bits 4..0) */
#define M68705_CC_C 0x01u
#define M68705_CC_Z 0x02u
#define M68705_CC_N 0x04u
#define M68705_CC_I 0x08u
#define M68705_CC_H 0x10u

/* Ports: 0 = Port A (open-drain), 1 = Port B, 2 = Port C (4-bit) */
#define M68705_PORT_A 0
#define M68705_PORT_B 1
#define M68705_PORT_C 2

/* Interrupt vectors (11-bit address space 0x000..0x7FF) */
#define M68705_VEC_TIMER 0x7F8u
#define M68705_VEC_INT   0x7FAu
#define M68705_VEC_SWI   0x7FCu
#define M68705_VEC_RESET 0x7FEu

typedef uint8_t (*M68705PortReadCb)(void *ctx, int port);
typedef void    (*M68705PortWriteCb)(void *ctx, int port, uint8_t data, uint8_t ddr_mask);

typedef struct {
    /* Architectural registers */
    uint16_t pc;    /* 11-bit: 0x000..0x7FF */
    uint8_t  sp;    /* wraps 0x60..0x7F */
    uint8_t  a;
    uint8_t  x;
    uint8_t  cc;    /* H I N Z C in bits 4..0 */

    /* Interrupts */
    uint8_t  irq_line;           /* external /INT state (0=clear, 1=asserted) */
    uint8_t  timer_irq_line;     /* internal timer IRQ state (level-sensitive) */
    uint8_t  pending_interrupts; /* bit 0 = /INT (edge-latched), bit 1 = TIMER (level) */
    uint8_t  in_reset;           /* 1 while held in reset */

    /* Ports A (0), B (1), C (2, 4-bit mask 0xF0) */
    uint8_t  port_input[3];
    uint8_t  port_latch[3];
    uint8_t  port_ddr[3];

    /* Timer / Counter (TDR 0x08, TCR 0x09) + MOR (0x784) */
    uint8_t  tdr;
    uint8_t  tcr;
    uint8_t  prescale;
    uint8_t  timer_mor_mode; /* 1 if MOR bit 6 (0x40) set, else programmable */
    uint8_t  timer_divisor;  /* 0..7 => divide by 2^divisor */
    uint8_t  timer_source;   /* 0=CLOCK, 1=CLOCK&TIN, 2=DISABLED, 3=TIN */
    uint8_t  timer_pin;      /* external TIMER pin (default 1) */
    uint32_t timer_edges;

    /* EPROM programming control register (0x0B) */
    uint8_t  pcr;

    /* Internal 112-byte RAM (0x10..0x7F) & 2 KB EPROM (0x000..0x7FF; 0x80..0x7FF active) */
    uint8_t  ram[112];
    uint8_t  rom[0x800];

    /* Timing & callbacks */
    uint64_t cycles;
    M68705PortReadCb  port_r_cb;
    M68705PortWriteCb port_w_cb;
    void             *cb_ctx;
} M68705;

void m68705_init(M68705 *m, const uint8_t rom[0x800],
                 M68705PortReadCb r_cb, M68705PortWriteCb w_cb, void *cb_ctx);
void m68705_reset(M68705 *m);
void m68705_set_reset(M68705 *m, int asserted);
void m68705_set_irq(M68705 *m, int asserted);
void m68705_set_port_input(M68705 *m, int port, uint8_t val);
int  m68705_step(M68705 *m);
void m68705_run(M68705 *m, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* ARCADE_M68705_H */

#ifndef MARIO_I8039_H
#define MARIO_I8039_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* POD serializable state of M58715 / Intel 8039 + Mario Bros. sound latches */
typedef struct {
    uint8_t  ram[128];

    uint16_t pc;
    uint16_t prev_pc;
    uint16_t a11;

    uint8_t  a;
    uint8_t  psw;
    uint8_t  f1;
    uint8_t  p1;
    uint8_t  p2;

    uint8_t  timer;
    uint8_t  prescaler;
    uint8_t  t1_history;
    uint8_t  timecount_enabled; /* bit 0 = timer, bit 1 = counter */

    uint8_t  irq_state;
    uint8_t  irq_polled;
    uint8_t  irq_in_progress;
    uint8_t  timer_overflow;
    uint8_t  timer_flag;
    uint8_t  tirq_enabled;
    uint8_t  xirq_enabled;

    /* Mario Bros. board latches (mario.cpp:323-383, 873-882) */
    uint8_t  latch0; /* Z80 0x7E00 write: sound command read via BUS when P2.7=1 */
    uint8_t  latch1; /* Z80 0x7F03..0x7F06: crab/turtle/fly/coin -> Port 1 input */
    uint8_t  latch3; /* Z80 0x7F01..0x7F02: get coin/ice -> T0/T1 inputs */
    uint8_t  dac;    /* 8-bit DAC output written via BUS */

    /* Diagnostics */
    uint64_t cycles;
    uint64_t irq_count;
    uint64_t dac_writes;
    uint64_t tune_reads;
} I8039State;

typedef struct {
    uint8_t    rom[0x1000]; /* 4 KB external ROM tma1-c-6k_e.6k */
    I8039State st;
} I8039;

void i8039_reset(I8039 *m);
int  i8039_step(I8039 *m);

void i8039_set_latch0(I8039 *m, uint8_t val);
void i8039_set_latch1_bit(I8039 *m, uint8_t bit, uint8_t val);
void i8039_set_latch3_bit(I8039 *m, uint8_t bit, uint8_t val);
void i8039_set_irq(I8039 *m, int state);

#ifdef __cplusplus
}
#endif

#endif /* MARIO_I8039_H */

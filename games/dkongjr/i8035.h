#ifndef DKJR_I8035_H
#define DKJR_I8035_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* POD serializable state of Intel 8035 / MB8884 + dkongjr board sound latches */
typedef struct {
    uint8_t  ram[64];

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

    /* Board latches (dkong_a.cpp:1391-1426) */
    uint8_t  ls174_3d;  /* Z80 0x7C00 write; maskout=0xE0, NO inversion */
    uint8_t  ls259_4h;  /* Z80 0x7C81 write; bit 1 -> vp2 bit 6 */
    uint8_t  dev_6h;    /* Z80 0x7D00..0x7D07 bit writes */
    uint8_t  vp2;       /* Virtual Port 2 latch */
    uint8_t  dac;       /* 8-bit DAC value (Port 1 output) */

    /* Diagnostics */
    uint64_t cycles;
    uint64_t irq_count;
    uint64_t dac_writes;
} I8035State;

typedef struct {
    uint8_t    rom[0x1000]; /* 4 KB djr1-c_3h.3h */
    I8035State st;
} I8035;

void i8035_reset(I8035 *m);
int  i8035_step(I8035 *m);

void i8035_set_cmd(I8035 *m, uint8_t val);
void i8035_set_4h_bit1(I8035 *m, uint8_t val);
void i8035_set_6h_bit(I8035 *m, uint8_t bit, uint8_t val);
void i8035_set_irq(I8035 *m, int state);

#ifdef __cplusplus
}
#endif

#endif /* DKJR_I8035_H */

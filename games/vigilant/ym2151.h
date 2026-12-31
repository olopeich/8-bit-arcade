#ifndef VIGILANT_YM2151_H
#define VIGILANT_YM2151_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Pure-POD clean-room Yamaha YM2151 (OPM = 8x 4-op FM + LFO + noise + Timers A/B)
 * modeled after MAME ymfm (ymfm_opm.cpp, ymfm_fm.ipp — BSD-3-Clause).
 */

typedef struct {
    uint32_t phase;           /* 20-bit phase accumulator */
    uint16_t env_att;         /* 10-bit EG attenuation (0=loud, 0x3FF=silent) */
    uint8_t  env_state;       /* 0=attack, 1=decay, 2=sustain, 3=release */
    uint8_t  key_state;       /* 0=off, 1=on */
} Ym2151Op;

typedef struct {
    Ym2151Op op[4];           /* M1, C1, M2, C2 (slots 0, 1, 2, 3) */
    int16_t  fb[2];           /* M1 feedback history */
} Ym2151Ch;

typedef struct {
    /* Registers & latching (0x1A holds internal PM depth redirected from 0x19 bit 7) */
    uint8_t  regs[256];
    uint8_t  addr;
    uint8_t  status;          /* bit0=Timer A, bit1=Timer B */
    uint8_t  pad0[2];

    /* FM engine state */
    Ym2151Ch ch[8];
    uint32_t eg_counter;      /* 12-bit global EG counter */
    uint8_t  eg_timer;        /* Divides FM clock by 3 */
    uint8_t  noise_counter;
    uint8_t  noise_state;
    uint8_t  lfo_am;
    uint32_t noise_lfsr;      /* 17-bit LFSR shifted continuously */
    uint32_t lfo_counter;     /* 30-bit fractional LFO phase */
    int32_t  last_l;          /* Last stereo left FM output */
    int32_t  last_r;          /* Last stereo right FM output */

    /* Timers A (10-bit) & B (8-bit, prescaled by 16 FM ticks) */
    uint32_t timer_a_cnt;
    uint32_t timer_b_cnt;
    uint32_t timer_b_sub;

    /* Fractional clock accumulator for resampling to output sample rate */
    double   fm_accum;

    /* Diagnostics */
    uint64_t reg_writes;
    uint64_t key_ons;
} Ym2151;

void    ym2151_init_tables(void);
void    ym2151_reset(Ym2151 *y);
void    ym2151_write(Ym2151 *y, uint8_t offset, uint8_t data);
uint8_t ym2151_read(const Ym2151 *y, uint8_t offset);

static inline int ym2151_irq_active(const Ym2151 *y) {
    return (y->status & 0x03u) != 0u;
}

/* Advance chip by 1 output sample at `out_rate` Hz given `clock_hz` input clock.
 * Returns mono mixed sample (L+R averaged) scaled for clean headroom.
 */
float   ym2151_render_sample(Ym2151 *y, double clock_hz, double out_rate);
void    ym2151_render_stereo(Ym2151 *y, double clock_hz, double out_rate, float *out_l, float *out_r);

#ifdef __cplusplus
}
#endif

#endif /* VIGILANT_YM2151_H */

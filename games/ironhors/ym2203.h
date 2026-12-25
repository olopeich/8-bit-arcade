#ifndef IRONHORS_YM2203_H
#define IRONHORS_YM2203_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Pure-POD clean-room Yamaha YM2203 (OPN = 3x 4-op FM + 3-ch SSG) emulator
 * modeled after MAME ymfm (ymfm_opn.cpp, ymfm_ssg.cpp, ymfm_fm.ipp — BSD-3-Clause).
 */

typedef struct {
    uint32_t phase;           /* 20-bit phase accumulator */
    uint16_t env_att;         /* 10-bit EG attenuation (0=loud, 0x3FF=silent) */
    uint8_t  env_state;       /* 0=attack, 1=decay, 2=sustain, 3=release */
    uint8_t  key_state;       /* 0=off, 1=on */
    uint8_t  ssg_inv;         /* SSG-EG inversion bit */
    uint8_t  pad;
} Ym2203Op;

typedef struct {
    Ym2203Op op[4];           /* S1, S2, S3, S4 */
    int16_t  fb[2];           /* S1 feedback history */
} Ym2203Ch;

typedef struct {
    /* Registers & latching */
    uint8_t  regs[256];
    uint8_t  addr;
    uint8_t  freq_latch;      /* Latch for 0xA4..0xA6 / 0xAC..0xAE */
    uint8_t  prescale;        /* 6 (default), 3, or 2 */
    uint8_t  status;          /* bit0=Timer A, bit1=Timer B */

    /* FM engine state */
    Ym2203Ch ch[3];
    uint32_t eg_counter;      /* 12-bit global EG counter */
    uint8_t  eg_timer;        /* Divides FM clock by 3 */
    uint8_t  pad0[3];
    int32_t  last_fm;         /* Last mono FM output (signed 14-bit range) */

    /* Timers A (10-bit) & B (8-bit) */
    uint32_t timer_a_cnt;
    uint32_t timer_b_cnt;
    uint32_t timer_b_sub;

    /* SSG (AY-3-8910) engine state */
    uint16_t ssg_tone_cnt[3];
    uint8_t  ssg_tone_state[3];
    uint8_t  ssg_pad;
    uint16_t ssg_noise_cnt;
    uint32_t ssg_noise_lfsr;
    uint16_t ssg_env_cnt;
    uint8_t  ssg_env_state;
    uint8_t  ssg_pad2;
    int32_t  last_ssg[3];

    /* Fractional clock accumulators for resampling to output sample rate */
    double   fm_accum;
    double   ssg_accum;

    /* Diagnostics */
    uint64_t reg_writes;
    uint64_t key_ons;
} Ym2203;

void    ym2203_init_tables(void);
void    ym2203_reset(Ym2203 *y);
void    ym2203_write(Ym2203 *y, uint8_t offset, uint8_t data);
uint8_t ym2203_read(const Ym2203 *y, uint8_t offset);

/* Advance chip by 1 output sample at `out_rate` Hz given `clock_hz` input clock.
 * Returns mono mixed sample in approximately [-1.0, +1.0] (before master scaling).
 */
float   ym2203_render_sample(Ym2203 *y, double clock_hz, double out_rate);
void    ym2203_render_channels(Ym2203 *y, double clock_hz, double out_rate, float *out_fm, float out_ssg[3]);

#ifdef __cplusplus
}
#endif

#endif /* IRONHORS_YM2203_H */

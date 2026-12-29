#ifndef RENEGADE_YM3526_H
#define RENEGADE_YM3526_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Yamaha YM3526 (OPL1) synthesizer (BSD-3-Clause).
 * POD struct (no pointers) so save/restore is a plain struct copy.
 */

typedef struct {
    uint32_t phase;      /* 20-bit phase accumulator (upper 10 bits = table idx) */
    uint8_t  am;         /* tremolo enable */
    uint8_t  vib;        /* vibrato enable */
    uint8_t  egt;        /* sustain enable (1 = hold SL until key off) */
    uint8_t  ksr;        /* key scale rate */
    uint8_t  mult;       /* frequency multiplier nibble */
    uint8_t  ksl;        /* key scale level (0..3) */
    uint8_t  tl;         /* total level (0..63) */
    uint8_t  ar;         /* attack rate (0..15) */
    uint8_t  dr;         /* decay rate (0..15) */
    uint8_t  sl;         /* sustain level (0..15) */
    uint8_t  rr;         /* release rate (0..15) */
    uint8_t  eg_state;   /* 0=OFF, 1=ATTACK, 2=DECAY, 3=SUSTAIN, 4=RELEASE */
    uint16_t eg_level;   /* 9-bit attenuation (0=loudest, 511=silent) */
    uint8_t  key_on;     /* bit 0 = FM key, bit 1 = rhythm key */
    int16_t  out;        /* last sample output */
    int16_t  prev_out;   /* previous output (for feedback) */
} Ym3526Op;

typedef struct {
    uint16_t fnum;       /* 10-bit F-Number */
    uint8_t  block;      /* 3-bit octave block */
    uint8_t  kon;        /* key-on bit */
    uint8_t  fb;         /* feedback (0..7) */
    uint8_t  cnt;        /* connection (0=FM, 1=additive) */
} Ym3526Ch;

typedef struct {
    uint32_t clock_hz;
    uint8_t  regs[256];
    uint8_t  addr_latch;

    Ym3526Op op[18];
    Ym3526Ch ch[9];

    /* Rhythm / global mode (reg 0xBD) */
    uint8_t  am_depth;
    uint8_t  vib_depth;
    uint8_t  rhythm_en;
    uint8_t  rhythm_bits;

    /* Envelope, LFO & noise state */
    uint32_t eg_timer;
    uint32_t eg_cnt;
    uint32_t lfo_am_cnt;
    uint32_t lfo_vib_cnt;
    uint32_t noise_lfsr;

    /* Timers 1 & 2 (OPL dividers: T1 = 4 samples, T2 = 16 samples) */
    uint8_t  t1_preset;
    uint8_t  t2_preset;
    uint8_t  t1_val;
    uint8_t  t2_val;
    uint8_t  t1_sub;
    uint8_t  t2_sub;
    uint8_t  t1_run;
    uint8_t  t2_run;
    uint8_t  t1_mask;
    uint8_t  t2_mask;
    uint8_t  status;     /* bit 7=IRQ, bit 6=T1 flag, bit 5=T2 flag */
    uint32_t timer_sub;  /* 0..15 sample counter for timers */

    /* Sample accumulator relative to chip clock (internal rate = clock / 72) */
    double   cyc_accum;
    int16_t  last_sample;
} Ym3526;

void    ym3526_init(Ym3526 *ym, uint32_t clock_hz);
void    ym3526_reset(Ym3526 *ym);
void    ym3526_write_addr(Ym3526 *ym, uint8_t addr);
void    ym3526_write_data(Ym3526 *ym, uint8_t val);
uint8_t ym3526_read_status(const Ym3526 *ym);
int     ym3526_irq_active(const Ym3526 *ym);
int16_t ym3526_step_sample(Ym3526 *ym);

#ifdef __cplusplus
}
#endif

#endif /* RENEGADE_YM3526_H */

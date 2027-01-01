#ifndef PANG_YM2413_H
#define PANG_YM2413_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Pure-POD clean-room Yamaha YM2413 (OPLL) 9-channel 2-op FM + 5-voice rhythm
 * synthesizer (BSD-3-Clause). Internal sample rate = clock_hz / 72.
 */

#define YM2413_CHANNELS 9
#define YM2413_SLOTS    18

typedef struct {
    /* Phase generator */
    uint32_t phase;      /* 19-bit phase accumulator (10-bit integer + 9-bit frac) */
    uint32_t pg_step;    /* phase increment per internal sample */

    /* Envelope generator */
    uint8_t  eg_state;   /* 0=IDLE, 1=ATTACK, 2=DECAY, 3=SUSTAIN, 4=RELEASE, 5=DAMP */
    uint8_t  eg_out;     /* 0 (max vol) .. 127 (silence), 0.375 dB/step */
    uint8_t  key_on;     /* active key flag */
    uint8_t  pad0;

    /* Per-slot cached parameters */
    int32_t  feedback[2];
    int32_t  last_out;
} Ym2413Slot;

typedef struct {
    uint8_t    regs[0x40];
    uint8_t    addr_latch;
    uint8_t    rhythm_mode;
    uint8_t    rhythm_prev;
    uint8_t    pad0;

    uint32_t   eg_counter;
    uint32_t   am_phase;
    uint32_t   pm_phase;
    uint32_t   noise_lfsr;

    Ym2413Slot slots[YM2413_SLOTS];

    /* Resampler state for arbitrary output rates */
    double     sample_accum;
    float      last_out;

    /* Diagnostics */
    uint64_t   reg_writes;
} Ym2413;

void  ym2413_init_tables(void);
void  ym2413_reset(Ym2413 *ym);
void  ym2413_write_addr(Ym2413 *ym, uint8_t addr);
void  ym2413_write_data(Ym2413 *ym, uint8_t data);
float ym2413_step_internal(Ym2413 *ym);
float ym2413_render_sample(Ym2413 *ym, double clock_hz, double out_rate);

#ifdef __cplusplus
}
#endif

#endif /* PANG_YM2413_H */

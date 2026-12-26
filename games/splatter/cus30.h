#ifndef SPLATTER_CUS30_H
#define SPLATTER_CUS30_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Pure-POD clean-room Namco CUS30 8-channel stereo wavetable + noise PSG
 * modeled after MAME src/devices/sound/namco.cpp (BSD-3-Clause).
 *
 * Clock: 49.152 MHz / 2048 / 2 = 12,000 Hz -> 4x doubling = 192,000 Hz internal rate
 * (m_f_fracbits = 19, noise hold_time = 8).
 */

typedef struct {
    uint32_t frequency;
    uint32_t counter;
    uint32_t noise_counter;
    int32_t  noise_seed;
    int32_t  noise_hold;
    uint8_t  vol_l;
    uint8_t  vol_r;
    uint8_t  wave_sel;
    uint8_t  noise_sw;
    uint8_t  noise_state;
} Cus30Voice;

typedef struct {
    uint8_t    waveram[0x100];    /* 0x000..0x0FF: 16 x 32 packed 4-bit waveforms */
    uint8_t    soundregs[0x40];   /* 0x100..0x13F: 8 x 8 voice registers */
    uint8_t    sharedram[0x2C0];  /* 0x140..0x3FF: shared CPU RAM */
    Cus30Voice ch[8];
    double     tick_accum;
    int32_t    last_l;
    int32_t    last_r;
    uint64_t   reg_writes;
} Cus30;

void    cus30_reset(Cus30 *c);
uint8_t cus30_read(const Cus30 *c, uint16_t off);
void    cus30_write(Cus30 *c, uint16_t off, uint8_t val);
void    cus30_render_stereo(Cus30 *c, double out_rate, float *out_l, float *out_r);

#ifdef __cplusplus
}
#endif

#endif /* SPLATTER_CUS30_H */

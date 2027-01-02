#ifndef SCRAMBLE_AY8910_H
#define SCRAMBLE_AY8910_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint8_t (*AyPortReadCb)(void *user);
typedef void    (*AyPortWriteCb)(void *user, uint8_t val);

typedef struct {
    uint8_t  regs[16];
    uint8_t  addr_latch;

    /* Tone channels A, B, C */
    uint32_t tone_count[3];
    uint8_t  tone_out[3];

    /* Noise generator (17-bit LFSR) */
    uint32_t noise_count;
    uint32_t noise_rng;
    uint8_t  noise_out;

    /* Hardware envelope generator */
    uint32_t env_count;
    int32_t  env_step;
    uint8_t  env_holding;
    uint8_t  env_attack;
    uint8_t  env_alternate;
    uint8_t  env_hold;
    uint8_t  env_continue;
    uint8_t  env_volume;

    /* Fractional clock accumulator for AY core tick (clock / 8) */
    double   tick_accum;
    uint32_t clock_hz;

    /* Port callbacks (saved/restored as NULL and re-attached by audio module) */
    AyPortReadCb  port_a_r;
    AyPortReadCb  port_b_r;
    AyPortWriteCb port_a_w;
    AyPortWriteCb port_b_w;
    void         *user;
} AY8910;

void    ay8910_init(AY8910 *ay, uint32_t clock_hz);
void    ay8910_reset(AY8910 *ay);
void    ay8910_write_addr(AY8910 *ay, uint8_t addr);
void    ay8910_write_data(AY8910 *ay, uint8_t data);
uint8_t ay8910_read_data(const AY8910 *ay);
void    ay8910_sample_channels(AY8910 *ay, double sample_rate, float out_ch[3]);
float   ay8910_sample(AY8910 *ay, double sample_rate);

#ifdef __cplusplus
}
#endif

#endif /* SCRAMBLE_AY8910_H */

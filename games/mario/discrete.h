#ifndef MARIO_DISCRETE_H
#define MARIO_DISCRETE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room analytical model of Mario Bros. discrete sound circuits
 * from MAME src/mame/nintendo/nl_mario.cpp (BSD-3-Clause):
 *   - snd0 (0x7C00): Mario walk  (74123 + RC sweep + 2x SN74LS629 XOR)
 *   - snd1 (0x7C80): Luigi walk  (74123 + RC sweep + 2x SN74LS629 XOR)
 *   - snd7 (0x7F07): Skid sound  (74123 + CD4020 + 2x SN74LS629 XOR)
 *   - DAC LM3900 input bandpass/lowpass filter + R/C mixer
 */
typedef struct {
    double   sr;
    double   dt;

    /* Walk/skid 74123 monostable timers (seconds remaining) */
    double   walk_t[2];
    double   walk_env[2];
    double   walk_ph_a[2];
    double   walk_ph_b[2];

    double   skid_t;
    double   skid_env_a;
    double   skid_env_b;
    double   skid_ph_a;
    double   skid_ph_b;
    uint32_t skid_cnt;
    uint8_t  skid_in;

    /* DAC LM3900 filter & mixer LPF */
    double   dac_lp1;
    double   dac_lp2;
    double   mix_lp;

    /* Diagnostics */
    uint64_t triggers;
} MarioDiscrete;

void   mario_discrete_init(MarioDiscrete *d, double sample_rate);
void   mario_discrete_reset(MarioDiscrete *d);
void   mario_discrete_trigger_walk(MarioDiscrete *d, int player);
void   mario_discrete_set_skid(MarioDiscrete *d, int active);
double mario_discrete_step(MarioDiscrete *d, double dac_v);

#ifdef __cplusplus
}
#endif

#endif /* MARIO_DISCRETE_H */

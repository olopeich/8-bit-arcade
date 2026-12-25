#include "discrete.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* TI SN74LS629 VCO approximation (RNG = 5V, C in farads).
 * Matches datasheet/netlist behavior: low Fc ~0.18/C rising strongly toward Vfc=4.5V.
 */
static inline double ls629_freq(double v_fc, double cap_f) {
    if (v_fc < 0.0) v_fc = 0.0;
    if (v_fc > 4.5) v_fc = 4.5;
    double k = 0.000018 + 0.000095 * (v_fc / 4.5) * (0.45 + 0.55 * (v_fc / 4.5));
    double f = k / cap_f;
    if (f < 20.0) f = 20.0;
    if (f > 18000.0) f = 18000.0;
    return f;
}

void mario_discrete_init(MarioDiscrete *d, double sample_rate) {
    memset(d, 0, sizeof(*d));
    d->sr = (sample_rate > 1000.0) ? sample_rate : 44100.0;
    d->dt = 1.0 / d->sr;
}

void mario_discrete_reset(MarioDiscrete *d) {
    double sr = d->sr;
    double dt = d->dt;
    memset(d, 0, sizeof(*d));
    d->sr = sr;
    d->dt = dt;
}

void mario_discrete_trigger_walk(MarioDiscrete *d, int player) {
    int p = (player & 1);
    /* 74123 pulse ~0.45 * R * C:
     *   Mario: R17=27k, C14=4.7uF -> ~57 ms
     *   Luigi: R18=30k, C15=4.7uF -> ~63 ms
     */
    d->walk_t[p] = (p == 0) ? 0.057 : 0.063;
    d->triggers++;
}

void mario_discrete_set_skid(MarioDiscrete *d, int active) {
    uint8_t a = active ? 1u : 0u;
    /* Triggered on falling edge of SOUND7 (data ^ 1 inverted in mario.cpp:380) */
    if (a && !d->skid_in) {
        /* 74123: R61=47k, C41=4.7uF -> ~100 ms */
        d->skid_t = 0.100;
        d->triggers++;
    }
    d->skid_in = a;
}

double mario_discrete_step(MarioDiscrete *d, double dac_v) {
    const double dt = d->dt;

    /* 1) Mario & Luigi walk sounds (R20=22k, R19=22k) */
    static const double walk_tau[2] = { 4700.0 * 10e-6, 4700.0 * 4.7e-6 };
    static const double walk_ca[2]  = { 3.9e-9, 39e-9 };
    static const double walk_cb[2]  = { 22e-9,  6.8e-9 };
    double walk_out[2] = { 0.0, 0.0 };

    for (int i = 0; i < 2; i++) {
        double target = (d->walk_t[i] > 0.0) ? 0.0 : 4.2;
        double alpha = 1.0 - exp(-dt / walk_tau[i]);
        d->walk_env[i] += alpha * (target - d->walk_env[i]);

        if (d->walk_t[i] > 0.0) {
            d->walk_t[i] -= dt;
            if (d->walk_t[i] < 0.0) d->walk_t[i] = 0.0;

            double fa = ls629_freq(d->walk_env[i], walk_ca[i]);
            double fb = ls629_freq(d->walk_env[i], walk_cb[i]);
            d->walk_ph_a[i] += fa * dt;
            if (d->walk_ph_a[i] >= 1.0) d->walk_ph_a[i] -= floor(d->walk_ph_a[i]);
            d->walk_ph_b[i] += fb * dt;
            if (d->walk_ph_b[i] >= 1.0) d->walk_ph_b[i] -= floor(d->walk_ph_b[i]);

            int ya = (d->walk_ph_a[i] < 0.5) ? 1 : 0;
            int yb = (d->walk_ph_b[i] < 0.5) ? 1 : 0;
            walk_out[i] = (ya ^ yb) ? 1.0 : -1.0;
        }
    }

    /* 2) Skid sound (R41=100k): dual VCO + CD4020 Q4/Q12 */
    double skid_out = 0.0;
    {
        double target_a = (d->skid_t > 0.0) ? 0.0 : 4.2;
        double alpha_a = 1.0 - exp(-dt / (10000.0 * 3.3e-6));
        d->skid_env_a += alpha_a * (target_a - d->skid_env_a);

        double q12 = ((d->skid_cnt >> 11) & 1u) ? 4.2 : 0.0;
        double alpha_b = 1.0 - exp(-dt / (20000.0 * 3.3e-6));
        d->skid_env_b += alpha_b * ((4.2 - q12) - d->skid_env_b);

        double fb = ls629_freq(d->skid_env_b, 4.7e-9);
        d->skid_ph_b += fb * dt;
        if (d->skid_ph_b >= 1.0) {
            uint32_t ticks = (uint32_t)floor(d->skid_ph_b);
            d->skid_ph_b -= (double)ticks;
            d->skid_cnt += ticks;
        }

        if (d->skid_t > 0.0) {
            d->skid_t -= dt;
            if (d->skid_t < 0.0) d->skid_t = 0.0;

            double fa = ls629_freq(d->skid_env_a, 22e-9);
            d->skid_ph_a += fa * dt;
            if (d->skid_ph_a >= 1.0) d->skid_ph_a -= floor(d->skid_ph_a);

            int ya = (d->skid_ph_a < 0.5) ? 1 : 0;
            int q4 = (int)((d->skid_cnt >> 3) & 1u);
            skid_out = (ya ^ q4) ? 1.0 : -1.0;
        }
    }

    /* 3) DAC LM3900 active low-pass (~2.1 kHz) matching nl_mario_dac */
    double a_dac = 1.0 - exp(-2.0 * M_PI * 2400.0 * dt);
    d->dac_lp1 += a_dac * (dac_v - d->dac_lp1);
    d->dac_lp2 += a_dac * (d->dac_lp1 - d->dac_lp2);

    /* 4) Resistor mixer: R20=22k (Mario), R19=22k (Luigi), R40=22k (DAC), R41=100k (Skid) */
    double raw = 0.55 * d->dac_lp2 + 0.16 * walk_out[0] + 0.16 * walk_out[1] + 0.08 * skid_out;

    /* Output smoothing capacitor C31 (22 nF) ~1.1 kHz equivalent pole */
    double a_mix = 1.0 - exp(-2.0 * M_PI * 3500.0 * dt);
    d->mix_lp += a_mix * (raw - d->mix_lp);
    return d->mix_lp;
}

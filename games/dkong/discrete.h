#ifndef DKONG_DISCRETE_H
#define DKONG_DISCRETE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DISC_INV_TAB_SIZE 500

/* CD4049B 3-inverter oscillator (IS_TYPE1 for Jump, IS_TYPE2 for Walk) */
typedef struct {
    int    type;      /* 1 = IS_TYPE1, 2 = IS_TYPE2 */
    double v_cap;
    double v_g2_old;
    double w;
    double wc;
    double r1;
    double rp;
    double v_b;
    double clamp;
} DiscInvOsc;

/* dkong_custom_mixer (dkong_a.cpp:296-339) */
typedef struct {
    double i_in1[2];
    double r_total[2];
    double exp_c[2];
    double r3;
    double v_p;
    double out_v;
} DiscCustomMixer;

/* NE555 astable VCO driven by CV (DISC_555_OUT_ENERGY | DISC_555_OUT_DC) */
typedef struct {
    double dt;
    double t_charge;
    double t_discharge;
    double exp_charge;
    double exp_discharge;
    double v_charge;
    double v_out_high;
    double v_cap;
    int    flip_flop;
} Disc555;

/* DST_RCDISC_MODULATED (disc_flt.hxx:941-1008) */
typedef struct {
    double v_cap;
    double vp;
    double exp_low[2];
    double exp_high[4];
    double vd_gain[4];
    double gain[2];
} DiscRcDiscMod;

/* DST_RCDISC2 (disc_flt.hxx:642-663) */
typedef struct {
    double v_out;
    double in0;
    double in1;
    double exp0;
    double exp1;
} DiscRcDisc2;

/* DST_RCINTEGRATE TYPE1 (disc_flt.hxx:1209-1305) */
typedef struct {
    double v_cap;
    double v_ce;
    double r1;
    double r2;
    double r3;
    double vp;
    double gain_r1_r2;
    double f;
    double exp0;
    double exp1;
    double c_exp0;
    double c_exp1;
    double em_ic_0_7;
} DiscRcIntegrate;

/* DST_CRFILTER (disc_flt.hxx:50-75) */
typedef struct {
    double v_cap;
    double exp_c;
} DiscCrFilter;

/* 24-bit LFSR noise at CLOCK_2VF (4000 Hz) + LS161 up counter 0..7 */
typedef struct {
    uint32_t shift_reg;
    double   clock_accum;
    double   clock_step;
    int      prev_bit;
    int      counter;
} DiscLfsrNoise;

/* Full Donkey Kong discrete sound subsystem (POD serializable) */
typedef struct {
    double sample_rate;
    double dt;

    /* Active-high inputs from dev_6h bits 0..2 */
    uint8_t in_walk;
    uint8_t in_jump;
    uint8_t in_stomp;

    /* Stomp (0x7D02 / DS_SOUND2_INV) */
    DiscLfsrNoise   stomp_noise;
    DiscRcDiscMod   stomp_trig;
    DiscRcDisc2     stomp_env;
    DiscRcIntegrate stomp_int;

    /* Jump (0x7D01 / DS_SOUND1_INV) */
    DiscInvOsc      jump_osc;
    DiscCustomMixer jump_mix;
    Disc555         jump_vco;
    DiscRcDiscMod   jump_trig;
    DiscRcDisc2     jump_env;
    DiscRcIntegrate jump_int;

    /* Walk (0x7D00 / DS_SOUND0_INV) */
    DiscInvOsc      walk_osc;
    DiscCustomMixer walk_mix;
    Disc555         walk_vco;
    DiscRcDiscMod   walk_trig;
    DiscCrFilter    walk_cr;

    /* Final resistor mixer (dkong_mixer_desc) */
    double mix_r_total;
    double mix_in_gain;
    double mix_cf_exp;
    double mix_cf_state;

    /* Diagnostics */
    uint64_t walk_triggers;
    uint64_t jump_triggers;
    uint64_t stomp_triggers;
    double   peak_walk;
    double   peak_jump;
    double   peak_stomp;
} DkongDiscrete;

void   dkong_discrete_init(DkongDiscrete *d, double sample_rate);
void   dkong_discrete_reset(DkongDiscrete *d);
void   dkong_discrete_set_input(DkongDiscrete *d, int channel, int active);
double dkong_discrete_step(DkongDiscrete *d, double dac_voltage);

#ifdef __cplusplus
}
#endif

#endif /* DKONG_DISCRETE_H */

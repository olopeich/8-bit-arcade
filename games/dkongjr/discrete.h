#ifndef DKJR_DISCRETE_H
#define DKJR_DISCRETE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Retriggerable rising-edge LS123 oneshot */
typedef struct {
    int    prev_in;
    double remain;
} DkjrLs123;

/* RC low-pass filter */
typedef struct {
    double v_out;
    double exp_c;
} DkjrRcFilter;

/* CR high-pass filter with Vref */
typedef struct {
    double v_cap;
    double v_ref;
    double exp_c;
} DkjrCrFilter;

/* DST_RCDISC_MODULATED */
typedef struct {
    double v_cap;
    double vp;
    double exp_low[2];
    double exp_high[4];
    double vd_gain[4];
    double gain[2];
} DkjrRcDiscMod;

/* Full Donkey Kong Jr. discrete sound subsystem (POD serializable) */
typedef struct {
    double sample_rate;
    double dt;

    /* Active-high inputs from dev_6h (bits 0,1,2,7) and ls259.5h (bit 1 -> fall) */
    uint8_t in_walk;
    uint8_t in_jump;
    uint8_t in_climb;
    uint8_t in_walk_mode; /* DS_SOUND7 */
    uint8_t in_fall;      /* DS_SOUND9 */

    /* SOUND0 - Walk */
    DkjrLs123    walk_ls123;
    DkjrRcFilter walk_vco1_rc;
    DkjrRcFilter walk_vco2_rc;
    double       walk_vco1_phase;
    double       walk_vco2_phase;
    uint32_t     counter_6l; /* 14-bit counter NODE_100 */

    /* SOUND1 - Jump */
    DkjrLs123     jump_ls123;
    DkjrRcFilter  jump_vmod_rc;
    double        jump_vco_phase;
    DkjrRcDiscMod jump_mod;
    DkjrCrFilter  jump_cr;
    DkjrRcFilter  jump_rc;

    /* SOUND2 - Climb */
    uint32_t      climb_lfsr;
    double        climb_lfsr_accum;
    int           climb_noise_out;
    DkjrLs123     climb_ls123;
    DkjrRcDiscMod climb_mod;
    DkjrCrFilter  climb_cr;
    DkjrRcFilter  climb_rc;

    /* SOUND9 - Falling */
    DkjrRcFilter fall_vco_rc;
    double       fall_vco_phase;

    /* 5-channel resistor mixer (JR_R5, JR_R3, JR_R6, JR_R4, JR_R25, JR_C155) */
    double       mix_r_total;
    double       mix_cf_exp;
    double       mix_cf_state;
    DkjrCrFilter out_cr; /* 1000 ohm, JR_C13 */

    /* Diagnostics */
    uint64_t walk_triggers;
    uint64_t jump_triggers;
    uint64_t climb_triggers;
    uint64_t fall_triggers;
} DkjrDiscrete;

void   dkjr_discrete_init(DkjrDiscrete *d, double sample_rate);
void   dkjr_discrete_reset(DkjrDiscrete *d);
void   dkjr_discrete_set_input(DkjrDiscrete *d, int bit_idx, int active);
double dkjr_discrete_step(DkjrDiscrete *d, double dac_voltage);

#ifdef __cplusplus
}
#endif

#endif /* DKJR_DISCRETE_H */

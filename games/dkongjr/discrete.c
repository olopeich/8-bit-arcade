#include "discrete.h"

#include <math.h>
#include <string.h>

#define DKJR_SUP_V 5.0

/* Resistors from MAME dkong_a.cpp:760-782 */
#define JR_R2    120.0
#define JR_R3  100000.0
#define JR_R4   47000.0
#define JR_R5  150000.0
#define JR_R6   20000.0
#define JR_R8   47000.0
#define JR_R9   47000.0
#define JR_R10  10000.0
#define JR_R11  20000.0
#define JR_R12  10000.0
#define JR_R13  47000.0
#define JR_R14  30000.0
#define JR_R17  47000.0
#define JR_R18 100000.0
#define JR_R19    100.0
#define JR_R24   4700.0
#define JR_R25  47000.0
#define JR_R27  10000.0
#define JR_R28 100000.0

/* Capacitors from MAME dkong_a.cpp:785-807 */
#define JR_C13    4.7e-6
#define JR_C14    4.7e-6
#define JR_C15   22.0e-6
#define JR_C16    3.3e-6
#define JR_C17    3.3e-6
#define JR_C21   56.0e-9
#define JR_C23    0.47e-6
#define JR_C24   47.0e-6
#define JR_C25    1.0e-6
#define JR_C26   47.0e-6
#define JR_C27   22.0e-6
#define JR_C28   10.0e-6
#define JR_C29   10.0e-6
#define JR_C30    0.47e-6
#define JR_C155  10.0e-9

/* Breadboarded 74LS624 V->Hz tables from MAME dkong_a.cpp:903-1053 */
static const double VCO_V_113[9]  = { 0.151, 0.25, 0.5, 0.75, 1.0, 2.0, 3.0, 4.0, 4.14 };
static const double VCO_HZ_113[9] = { 3139.0, 2883.0, 2820.0, 3336.0, 3805.0, 6498.0, 9796.0, 13440.0, 13980.0 };

static const double VCO_V_118[9]  = { 0.135, 0.25, 0.5, 0.75, 1.0, 2.0, 3.0, 4.0, 4.15 };
static const double VCO_HZ_118[9] = { 14450.0, 13320.0, 12980.0, 15150.0, 17270.0, 28230.0, 41910.0, 56950.0, 59400.0 };

static const double VCO_V_14[9]   = { 0.151, 0.25, 0.5, 0.75, 1.0, 2.0, 3.0, 4.0, 4.14 };
static const double VCO_HZ_14[9]  = { 313.0, 288.0, 275.0, 324.0, 370.0, 635.0, 965.0, 1325.0, 1378.0 };

static const double VCO_V_91[9]   = { 0.134, 0.25, 0.5, 0.75, 1.0, 2.0, 3.0, 4.0, 4.16 };
static const double VCO_HZ_91[9]  = { 570.0, 538.0, 489.0, 560.0, 636.0, 1003.0, 1484.0, 2016.0, 2111.0 };

static double vco_interp(double v, const double *tv, const double *thz, int n) {
    if (v <= tv[0]) return thz[0];
    if (v >= tv[n - 1]) return thz[n - 1];
    for (int i = 0; i < n - 1; i++) {
        if (v >= tv[i] && v <= tv[i + 1]) {
            double t = (v - tv[i]) / (tv[i + 1] - tv[i]);
            return thz[i] + t * (thz[i + 1] - thz[i]);
        }
    }
    return thz[n - 1];
}

static inline double ls123_duration(double r, double c) {
    return 0.25 * r * c * (1.0 + 700.0 / r);
}

static int ls123_step(DkjrLs123 *o, int trig_in, double duration_sec, double dt) {
    if (trig_in && !o->prev_in) {
        o->remain = duration_sec;
    }
    o->prev_in = trig_in;
    if (o->remain > 0.0) {
        o->remain -= dt;
        if (o->remain < 0.0) o->remain = 0.0;
        return 1;
    }
    return 0;
}

static void rcfilter_init(DkjrRcFilter *f, double r, double c, double dt) {
    f->v_out = 0.0;
    f->exp_c = 1.0 - exp(-dt / (r * c));
}

static inline double rcfilter_step(DkjrRcFilter *f, double in) {
    f->v_out += (in - f->v_out) * f->exp_c;
    return f->v_out;
}

static void crfilter_init(DkjrCrFilter *f, double r, double c, double v_ref, double dt) {
    f->v_cap = 0.0;
    f->v_ref = v_ref;
    f->exp_c = 1.0 - exp(-dt / (r * c));
}

static inline double crfilter_step(DkjrCrFilter *f, double in) {
    double v_out = in - f->v_cap;
    f->v_cap += (v_out - f->v_ref) * f->exp_c;
    return v_out;
}

static inline double res_par(double r1, double r2) {
    return (r1 * r2) / (r1 + r2);
}

static inline double res_div(double r1, double r2) {
    return r2 / (r1 + r2);
}

static void rcdisc_mod_init(DkjrRcDiscMod *m, double r1, double r2, double r3, double r4, double c, double vp, double dt) {
    memset(m, 0, sizeof(*m));
    m->vp = vp;
    double rc[2];
    rc[0] = r1 + r2; if (rc[0] < 1.0) rc[0] = 1.0;
    rc[1] = r2;      if (rc[1] < 1.0) rc[1] = 1.0;

    m->exp_low[0] = exp(-dt / (c * rc[0]));
    m->exp_low[1] = exp(-dt / (c * rc[1]));
    m->gain[0] = res_div(rc[0], r4);
    m->gain[1] = res_div(rc[1], r4);

    double rc2[2];
    rc2[0] = r4;
    rc2[1] = (r3 > 0.0) ? res_par(r3, r4) : r4;

    m->exp_high[0] = exp(-dt / (c * (rc[0] + rc2[0])));
    m->vd_gain[0]  = res_div(rc[0], rc2[0]);
    m->exp_high[1] = exp(-dt / (c * (rc[1] + rc2[0])));
    m->vd_gain[1]  = res_div(rc[1], rc2[0]);
    m->exp_high[2] = exp(-dt / (c * (rc[0] + rc2[1])));
    m->vd_gain[2]  = res_div(rc[0], rc2[1]);
    m->exp_high[3] = exp(-dt / (c * (rc[1] + rc2[1])));
    m->vd_gain[3]  = res_div(rc[1], rc2[1]);
}

static double rcdisc_mod_step(DkjrRcDiscMod *m, int in1_high, double in2) {
    int s1 = in1_high ? 1 : 0;
    int s2 = (in2 > 0.6) ? 1 : 0;
    int st = (s2 << 1) | s1;

    double u = s1 ? 0.0 : m->vp;
    double diff = u - m->v_cap;
    double vD = diff * m->vd_gain[st];
    double out;
    if (vD < -0.6) {
        diff = u + 0.6 - m->v_cap;
        diff -= diff * m->exp_low[s1];
        m->v_cap += diff;
        out = s2 ? 0.0 : -0.6;
    } else {
        diff -= diff * m->exp_high[st];
        m->v_cap += diff;
        out = s2 ? 0.0 : (u - m->v_cap) * m->gain[s1];
    }
    return out;
}

void dkjr_discrete_init(DkjrDiscrete *d, double sample_rate) {
    memset(d, 0, sizeof(*d));
    double dt = 1.0 / sample_rate;
    d->sample_rate = sample_rate;
    d->dt = dt;

    /* Avoid spurious LS123 triggers at reset (active-low lines idle high) */
    d->walk_ls123.prev_in = 1;
    d->jump_ls123.prev_in = 1;
    d->climb_ls123.prev_in = 1;

    /* SOUND0 - Walk */
    rcfilter_init(&d->walk_vco1_rc, JR_R10, JR_C17, dt);
    d->walk_vco1_rc.v_out = 4.14;
    rcfilter_init(&d->walk_vco2_rc, JR_R11, JR_C16, dt);
    d->walk_vco2_rc.v_out = 4.15;

    /* SOUND1 - Jump */
    double s1_rpar = (JR_R13 * JR_R12) / (JR_R13 + JR_R12);
    rcfilter_init(&d->jump_vmod_rc, s1_rpar, JR_C24, dt);
    d->jump_vmod_rc.v_out = 0.85;
    rcdisc_mod_init(&d->jump_mod, 120.0, JR_R27, 1.0, JR_R28, JR_C28, DKJR_SUP_V, dt);
    crfilter_init(&d->jump_cr, JR_R4, JR_C23, 2.5, dt);
    d->jump_cr.v_cap = -2.5;
    rcfilter_init(&d->jump_rc, JR_R19, JR_C21, dt);
    d->jump_rc.v_out = 2.5;

    /* SOUND2 - Climb */
    d->climb_lfsr = 0;
    rcdisc_mod_init(&d->climb_mod, 120.0, JR_R24, 1.0, JR_R18, JR_C29, DKJR_SUP_V, dt);
    crfilter_init(&d->climb_cr, JR_R6, JR_C30, 2.5, dt);
    d->climb_cr.v_cap = -2.5;
    rcfilter_init(&d->climb_rc, JR_R2, JR_C25, dt);
    d->climb_rc.v_out = 2.5;

    /* SOUND9 - Falling */
    rcfilter_init(&d->fall_vco_rc, JR_R14, JR_C26, dt);
    d->fall_vco_rc.v_out = 4.16;

    /* 5-channel resistor mixer (dkongjr_mixer_desc) */
    double g_tot = 1.0 / JR_R5 + 1.0 / JR_R3 + 1.0 / JR_R6 + 1.0 / JR_R4 + 1.0 / JR_R25;
    d->mix_r_total = 1.0 / g_tot;
    d->mix_cf_exp = 1.0 - exp(-dt / (d->mix_r_total * JR_C155));
    double idle_mix = (4.9 / JR_R5 + 4.9 / JR_R3 + 2.5 / JR_R6 + 2.5 / JR_R4) * d->mix_r_total;
    d->mix_cf_state = idle_mix;
    crfilter_init(&d->out_cr, 1000.0, JR_C13, 0.0, dt);
    d->out_cr.v_cap = idle_mix;
}

void dkjr_discrete_reset(DkjrDiscrete *d) {
    double sr = d->sample_rate;
    dkjr_discrete_init(d, sr);
}

void dkjr_discrete_set_input(DkjrDiscrete *d, int bit_idx, int active) {
    uint8_t v = active ? 1u : 0u;
    switch (bit_idx) {
        case 0:
            if (v && !d->in_walk) d->walk_triggers++;
            d->in_walk = v;
            break;
        case 1:
            if (v && !d->in_jump) d->jump_triggers++;
            d->in_jump = v;
            break;
        case 2:
            if (v && !d->in_climb) d->climb_triggers++;
            d->in_climb = v;
            break;
        case 7:
            d->in_walk_mode = v;
            break;
        case 9:
            if (v && !d->in_fall) d->fall_triggers++;
            d->in_fall = v;
            break;
        default:
            break;
    }
}

double dkjr_discrete_step(DkjrDiscrete *d, double dac_voltage) {
    const double dt = d->dt;

    /* Inverted inputs matching DISCRETE_INPUT_NOT(DS_SOUNDx_INV) */
    int s0_inv = d->in_walk      ? 0 : 1;
    int s1_inv = d->in_jump      ? 0 : 1;
    int s2_inv = d->in_climb     ? 0 : 1;
    int s7_inv = d->in_walk_mode ? 0 : 1;
    int s9_en  = d->in_fall      ? 1 : 0;

    /* ---- 1. SOUND0 - Walk ---- */
    int n110 = ls123_step(&d->walk_ls123, s0_inv, ls123_duration(JR_R8, JR_C14), dt);
    double n111_raw = n110 ? 0.151 : 4.14;
    double n111 = rcfilter_step(&d->walk_vco1_rc, n111_raw);
    double f113 = vco_interp(n111, VCO_V_113, VCO_HZ_113, 9);
    d->walk_vco1_phase += f113 * dt;
    if (d->walk_vco1_phase >= 1.0) d->walk_vco1_phase -= floor(d->walk_vco1_phase);
    int n113 = (d->walk_vco1_phase < 0.5) ? 1 : 0;

    int n106 = s7_inv ? ((int)(d->counter_6l >> 3) & 1) : ((int)(d->counter_6l >> 6) & 1);
    int n107 = s7_inv ? ((int)(d->counter_6l >> 11) & 1) : ((int)(d->counter_6l >> 12) & 1);
    int n105 = s7_inv ? n113 : 0;
    int n115 = n105 ^ n106;

    double n116_raw = n107 ? 0.135 : 4.15;
    double n116 = rcfilter_step(&d->walk_vco2_rc, n116_raw);
    double f118 = vco_interp(n116, VCO_V_118, VCO_HZ_118, 9);
    d->walk_vco2_phase += f118 * dt;
    if (d->walk_vco2_phase >= 1.0) {
        uint32_t ticks = (uint32_t)floor(d->walk_vco2_phase);
        d->walk_vco2_phase -= (double)ticks;
        d->counter_6l = (d->counter_6l + ticks) & 0x3FFFu;
    }

    double out_walk = (n110 && n115) ? 0.2 : 4.9;

    /* ---- 2. SOUND1 - Jump ---- */
    int n10 = ls123_step(&d->jump_ls123, s1_inv, ls123_duration(JR_R9, JR_C15), dt);
    double n11 = n10 ? 4.14 : 0.151;
    int n104 = (int)(d->counter_6l >> 11) & 1;
    double n12 = n104 ? 0.151 : 4.14;
    double n13_raw = (n11 / JR_R13 + n12 / JR_R12) * ((JR_R13 * JR_R12) / (JR_R13 + JR_R12));
    double n13 = rcfilter_step(&d->jump_vmod_rc, n13_raw);
    double f14 = vco_interp(n13, VCO_V_14, VCO_HZ_14, 9);
    d->jump_vco_phase += f14 * dt;
    if (d->jump_vco_phase >= 1.0) d->jump_vco_phase -= floor(d->jump_vco_phase);
    double n14 = (d->jump_vco_phase < 0.5) ? 1.0 : 0.0;
    double n16 = rcdisc_mod_step(&d->jump_mod, n10 ? 0 : 1, n14);
    double n17 = crfilter_step(&d->jump_cr, n16);
    double out_jump = rcfilter_step(&d->jump_rc, n17);

    /* ---- 3. SOUND2 - Climb ---- */
    d->climb_lfsr_accum += 710.0 * dt;
    while (d->climb_lfsr_accum >= 1.0) {
        d->climb_lfsr_accum -= 1.0;
        uint32_t f0 = ((d->climb_lfsr >> 2) ^ (d->climb_lfsr >> 15)) & 1u;
        uint32_t fb = f0 ^ 1u;
        d->climb_lfsr = ((d->climb_lfsr << 1) | fb) & 0xFFFFu;
        d->climb_noise_out = (int)fb;
    }
    int n25_inv = ls123_step(&d->climb_ls123, s2_inv, ls123_duration(JR_R17, JR_C27), dt) ? 0 : 1;
    double n26 = rcdisc_mod_step(&d->climb_mod, n25_inv, d->climb_noise_out ? 1.0 : 0.0);
    double n27 = crfilter_step(&d->climb_cr, n26);
    double out_climb = rcfilter_step(&d->climb_rc, n27);

    /* ---- 4. SOUND9 - Falling ---- */
    double n90_raw = s9_en ? 0.134 : 4.16;
    double n90 = rcfilter_step(&d->fall_vco_rc, n90_raw);
    double f91 = vco_interp(n90, VCO_V_91, VCO_HZ_91, 9);
    d->fall_vco_phase += f91 * dt;
    if (d->fall_vco_phase >= 1.0) d->fall_vco_phase -= floor(d->fall_vco_phase);
    int n91 = (d->fall_vco_phase < 0.5) ? 1 : 0;
    double out_fall = (s9_en && n91) ? 0.2 : 4.9;

    /* ---- 5. Resistor mixer + output CR filter ---- */
    double sum = (out_fall  / JR_R5)
               + (out_walk  / JR_R3)
               + (out_climb / JR_R6)
               + (out_jump  / JR_R4)
               + (dac_voltage / JR_R25);
    double mixed = sum * d->mix_r_total;
    d->mix_cf_state += (mixed - d->mix_cf_state) * d->mix_cf_exp;
    return crfilter_step(&d->out_cr, d->mix_cf_state);
}

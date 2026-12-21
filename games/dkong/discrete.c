#include "discrete.h"

#include <math.h>
#include <string.h>

#define DK_SUP_V 5.0
#define NE555_INTERNAL_R 5000.0
#define NE555_CV_R       ((5000.0 * 10000.0) / (5000.0 + 10000.0))

/* Resistors (dkong_a.cpp:99-138) */
#define DK_R1   47000.0
#define DK_R2   47000.0
#define DK_R3    5100.0
#define DK_R4    2000.0
#define DK_R5     750.0
#define DK_R6    4700.0
#define DK_R7   10000.0
#define DK_R8  100000.0
#define DK_R9   10000.0
#define DK_R10  10000.0
#define DK_R14  47000.0
#define DK_R15   5600.0
#define DK_R16   5600.0
#define DK_R17  10000.0
#define DK_R18   4700.0
#define DK_R24  47000.0
#define DK_R25   5100.0
#define DK_R26   2000.0
#define DK_R27    150.0
#define DK_R28   4700.0
#define DK_R29  10000.0
#define DK_R30 100000.0
#define DK_R31  10000.0
#define DK_R32  10000.0
#define DK_R35   1000.0
#define DK_R36   1000.0
#define DK_R38  18000.0
#define DK_R39 3300000.0
#define DK_R44   1200.0
#define DK_R45  10000.0
#define DK_R46  12000.0
#define DK_R47   4300.0
#define DK_R48  43000.0
#define DK_R49   1200.0
#define DK_R50  10000.0
#define DK_R51  10000.0

/* Capacitors (dkong_a.cpp:142-160) */
#define DK_C16   1.0e-6
#define DK_C17   4.7e-6
#define DK_C18   1.0e-6
#define DK_C19   1.0e-6
#define DK_C20   3.3e-6
#define DK_C21   1.0e-6
#define DK_C23   4.7e-6
#define DK_C24  10.0e-6
#define DK_C25   3.3e-6
#define DK_C26   3.3e-6
#define DK_C29   3.3e-6
#define DK_C30  10.0e-6
#define DK_C159 100.0e-9

/* Diode mixer voltages (dkong_a.cpp:184) */
#define DK_DIODE_V0 0.4
#define DK_DIODE_V1 0.8

/* Ebers-Moll constants for dst_rcintegrate (disc_flt.hxx:1204-1207) */
#define EM_IES    7.0e-15
#define EM_ALPHAT 0.99
#define EM_KT     0.026

static inline double res_par(double r1, double r2) {
    return (r1 * r2) / (r1 + r2);
}

static inline double res_div(double r1, double r2) {
    return r2 / (r1 + r2);
}

static inline double em_ic(double x) {
    double arg = x / EM_KT - 1.0;
    if (arg > 30.0) arg = 30.0;
    return EM_ALPHAT * EM_IES * exp(arg);
}

/* Shared CD4049B transfer table for DEFAULT_CD40XX_VALUES(5.0) */
static double g_cd4049_tab[DISC_INV_TAB_SIZE];
static int    g_cd4049_ready = 0;

static void init_cd4049_table(void) {
    if (g_cd4049_ready) {
        return;
    }
    const double vB      = DK_SUP_V;
    const double vOutLow = vB * 0.02;
    const double vOutHi  = vB * 0.98;
    const double vInFall = vB / 5.0 * 1.5;
    const double vInRise = vB / 5.0 * 3.5;

    double b = (log(-log(vOutLow / vB)) - log(-log(vOutHi / vB))) / log(vInRise / vInFall);
    double a = exp(log(-log(vOutLow / vB)) - b * log(vInRise / vB));

    for (int i = 0; i < DISC_INV_TAB_SIZE; i++) {
        double x = ((double)i / (double)(DISC_INV_TAB_SIZE - 1));
        if (x > 0.0) {
            g_cd4049_tab[i] = vB * exp(-a * pow(x, b));
        } else {
            g_cd4049_tab[i] = vB;
        }
    }
    g_cd4049_ready = 1;
}

static inline double cd4049_tf(double x) {
    if (x < 0.0) return DK_SUP_V;
    if (x <= DK_SUP_V) {
        int idx = (int)((double)(DISC_INV_TAB_SIZE - 1) * x / DK_SUP_V);
        if (idx < 0) idx = 0;
        if (idx >= DISC_INV_TAB_SIZE) idx = DISC_INV_TAB_SIZE - 1;
        return g_cd4049_tab[idx];
    }
    return g_cd4049_tab[DISC_INV_TAB_SIZE - 1];
}

static void inv_osc_init(DiscInvOsc *o, int type, double rc, double rp, double c, double dt) {
    memset(o, 0, sizeof(*o));
    o->type = type;
    o->r1 = rc;
    o->rp = rp;
    o->v_b = DK_SUP_V;
    o->clamp = 0.1;
    o->w  = exp(-dt / (rc * c));
    o->wc = exp(-dt / (res_par(rc, rp) * c));
}

static double inv_osc_step(DiscInvOsc *o) {
    double vI = o->v_cap + o->v_g2_old;
    double vG2, vG3;

    if (o->type == 1) {
        double vG1 = cd4049_tf(vI);
        vG2 = cd4049_tf(vG1);
        vG3 = cd4049_tf(vG2);
    } else {
        vG3 = cd4049_tf(vI);
        vG2 = cd4049_tf(vG3);
    }

    int clamped = 0;
    if (vI < -o->clamp) {
        vI = -o->clamp;
        clamped = 1;
    } else if (vI > o->v_b + o->clamp) {
        vI = o->v_b + o->clamp;
        clamped = 1;
    }

    double diff;
    if (clamped) {
        double ratio = o->rp / (o->rp + o->r1);
        diff = vG3 * ratio - (o->v_cap + vG2) + vI * (1.0 - ratio);
        diff = diff - diff * o->wc;
    } else {
        diff = vG3 - (o->v_cap + vG2);
        diff = diff - diff * o->w;
    }

    o->v_cap += diff;
    o->v_g2_old = vG2;
    return vG3;
}

static void custom_mixer_init(DiscCustomMixer *m, double r1, double r2, double r3, double r4, double c, double vp, double dt) {
    memset(m, 0, sizeof(*m));
    m->r3 = r3;
    m->v_p = vp;
    m->i_in1[0] = vp / (r1 + r2);
    m->i_in1[1] = 0.0;
    double r_in0 = res_par(r1 + r2, r3);
    double r_in1 = res_par(r2, r3);
    m->r_total[0] = res_par(r_in0 + r4, NE555_CV_R);
    m->r_total[1] = res_par(r_in1 + r4, NE555_CV_R);
    m->exp_c[0] = 1.0 - exp(-dt / (m->r_total[0] * c));
    m->exp_c[1] = 1.0 - exp(-dt / (m->r_total[1] * c));
}

static double custom_mixer_step(DiscCustomMixer *m, int in1, double in2) {
    int s = in1 ? 1 : 0;
    double i_total = m->v_p / NE555_INTERNAL_R + m->i_in1[s] + in2 / m->r3;
    m->out_v += (i_total * m->r_total[s] - m->out_v) * m->exp_c[s];
    return m->out_v;
}

static void ne555_init(Disc555 *n, double r1, double r2, double c, double v_pos, double v_high, double dt) {
    memset(n, 0, sizeof(*n));
    n->dt = dt;
    n->t_charge = (r1 + r2) * c;
    n->t_discharge = r2 * c;
    n->exp_charge = 1.0 - exp(-dt / n->t_charge);
    n->exp_discharge = 1.0 - exp(-dt / n->t_discharge);
    n->v_charge = v_pos;
    n->v_out_high = v_high;
    n->flip_flop = 1;
}

static double ne555_step_cv(Disc555 *n, double ctrl_v) {
    if (ctrl_v < 0.25) {
        return 0.0;
    }

    double threshold = ctrl_v;
    double trigger = ctrl_v * 0.5;
    double v_cap = n->v_cap;
    int flip_flop = n->flip_flop;

    if (v_cap >= threshold) {
        flip_flop = 0;
    } else if (v_cap <= trigger) {
        flip_flop = 1;
    }

    double dt = n->dt;
    double x_time = 0.0;
    int update_exp = 0;
    int guard = 16;

    do {
        double v_cap_next;
        if (flip_flop) {
            double e = update_exp ? (1.0 - exp(-dt / n->t_charge)) : n->exp_charge;
            v_cap_next = v_cap + (n->v_charge - v_cap) * e;
            dt = 0.0;
            if (v_cap_next >= threshold) {
                double denom = n->v_charge - v_cap;
                if (denom > 1.0e-9) {
                    double frac = (v_cap_next - threshold) / denom;
                    if (frac < 0.999999) {
                        dt = n->t_charge * log(1.0 / (1.0 - frac));
                    }
                }
                x_time = dt;
                v_cap_next = threshold;
                flip_flop = 0;
                update_exp = 1;
            }
        } else {
            double e = update_exp ? (1.0 - exp(-dt / n->t_discharge)) : n->exp_discharge;
            v_cap_next = v_cap - v_cap * e;
            dt = 0.0;
            if (v_cap_next <= trigger) {
                if (v_cap > 1.0e-9 && v_cap_next < trigger) {
                    double frac = (trigger - v_cap_next) / v_cap;
                    if (frac < 0.999999) {
                        dt = n->t_discharge * log(1.0 / (1.0 - frac));
                    }
                }
                x_time = dt;
                v_cap_next = trigger;
                flip_flop = 1;
                update_exp = 1;
            }
        }
        v_cap = v_cap_next;
    } while (dt > 1.0e-12 && --guard > 0);

    n->v_cap = v_cap;
    n->flip_flop = flip_flop;

    double ratio = x_time / n->dt;
    if (ratio <= 0.0) ratio = 1.0;
    if (ratio > 1.0) ratio = 1.0;
    return n->v_out_high * (flip_flop ? ratio : (1.0 - ratio));
}

static void rcdisc_mod_init(DiscRcDiscMod *m, double r1, double r2, double r3, double r4, double c, double vp, double dt) {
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

static double rcdisc_mod_step(DiscRcDiscMod *m, int in1_high, double in2) {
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

static void rcdisc2_init(DiscRcDisc2 *m, double in0, double in1, double r0, double r1, double c, double dt) {
    memset(m, 0, sizeof(*m));
    m->in0 = in0;
    m->in1 = in1;
    m->exp0 = exp(-dt / (r0 * c));
    m->exp1 = exp(-dt / (r1 * c));
}

static double rcdisc2_step(DiscRcDisc2 *m, int en) {
    double target = en ? m->in1 : m->in0;
    double e = en ? m->exp1 : m->exp0;
    double diff = target - m->v_out;
    m->v_out += diff - diff * e;
    return m->v_out;
}

static void rcint_init(DiscRcIntegrate *m, double r1, double r2, double r3, double c, double vp, double dt) {
    memset(m, 0, sizeof(*m));
    m->r1 = r1;
    m->r2 = r2;
    m->r3 = r3;
    m->vp = vp;
    m->gain_r1_r2 = res_div(r1, r2);
    double r = (r1 / r2) * r3 + r1 + r3;
    m->f = res_div(r3, r2);
    double e0_tau = -1.0 * r * m->f * c;
    double e1_tau = -1.0 * (r1 + r2) * c;
    m->exp0 = exp(dt / e0_tau);
    m->exp1 = exp(dt / e1_tau);
    m->c_exp0 = (c / e0_tau) * m->exp0;
    m->c_exp1 = (c / e1_tau) * m->exp1;
    m->em_ic_0_7 = em_ic(0.7);
}

static double rcint_step_type1(DiscRcIntegrate *m, double u) {
    double vP = m->vp;
    double iQ, vE, RG;

    if (u - 0.7 < m->v_cap * m->gain_r1_r2) {
        double diff = -m->v_cap;
        double iC = m->c_exp1 * diff;
        diff -= diff * m->exp1;
        m->v_cap += diff;
        iQ = 0.0;
        vE = m->v_cap * m->gain_r1_r2;
        RG = (fabs(iC) > 1.0e-18) ? (vE / iC) : 1.0e9;
    } else {
        double diff = (vP - m->v_ce) * m->f - m->v_cap;
        double iC = -m->c_exp0 * diff;
        diff -= diff * m->exp0;
        m->v_cap += diff;
        iQ = iC + (iC * m->r1 + m->v_cap) / m->r2;
        RG = (fabs(iQ) > 1.0e-18) ? ((vP - m->v_ce) / iQ) : 1.0e9;
        vE = (fabs(RG) > 1.0e-12) ? (((RG - m->r3) / RG) * (vP - m->v_ce)) : 0.0;
    }

    double iQc;
    if (u > 0.7 + vE) {
        vE = u - 0.7;
        iQc = m->em_ic_0_7;
    } else {
        iQc = em_ic(u - vE);
    }

    double vce = vP - RG * iQc;
    if (vce > vP - 0.1) vce = vP - 0.1;
    if (vce < 0.1) vce = 0.1;
    m->v_ce = 0.1 * vce + 0.9 * (vP - vE - iQ * m->r3);
    return m->v_cap;
}

static void crfilter_init(DiscCrFilter *f, double r, double c, double dt) {
    memset(f, 0, sizeof(*f));
    f->exp_c = 1.0 - exp(-dt / (r * c));
}

static double crfilter_step(DiscCrFilter *f, double in) {
    double v_out = in - f->v_cap;
    f->v_cap += v_out * f->exp_c;
    return v_out;
}

static inline double diode_mix2(double a, double b) {
    double m = 0.0;
    double va = a - DK_DIODE_V0;
    double vb = b - DK_DIODE_V1;
    if (va > m) m = va;
    if (vb > m) m = vb;
    return m;
}

static void lfsr_init(DiscLfsrNoise *l, double clock_hz, double sample_rate) {
    memset(l, 0, sizeof(*l));
    l->clock_step = clock_hz / sample_rate;
}

static double lfsr_step_stomp(DiscLfsrNoise *l) {
    /* 24-bit LFSR (dkong_lfsr): F0 = bit10 ^ bit23, shift in !F0 at bit 0 */
    l->clock_accum += l->clock_step;
    while (l->clock_accum >= 1.0) {
        l->clock_accum -= 1.0;
        uint32_t f0 = ((l->shift_reg >> 10) ^ (l->shift_reg >> 23)) & 1u;
        uint32_t in0 = f0 ^ 1u;
        l->shift_reg = ((l->shift_reg << 1) | in0) & 0x00FFFFFFu;

        int cur = (int)f0;
        if (!l->prev_bit && cur) {
            /* LS161 up counter 0..7 on rising edge */
            l->counter = (l->counter + 1) & 7;
        }
        l->prev_bit = cur;
    }
    return (l->counter > 3) ? DK_SUP_V : 0.0;
}

void dkong_discrete_init(DkongDiscrete *d, double sample_rate) {
    memset(d, 0, sizeof(*d));
    init_cd4049_table();

    double dt = 1.0 / sample_rate;
    d->sample_rate = sample_rate;
    d->dt = dt;

    /* Stomp (SOUND2) */
    lfsr_init(&d->stomp_noise, 4000.0, sample_rate);
    rcdisc_mod_init(&d->stomp_trig, DK_R10, 0.0, 0.0, DK_R9, DK_C21, DK_SUP_V, dt);
    rcdisc2_init(&d->stomp_env, DK_SUP_V, 0.0, DK_R8 + DK_R7, DK_R7, DK_C20, dt);
    rcint_init(&d->stomp_int, DK_R5, res_par(DK_R4 + DK_R3, DK_R6), 0.0, DK_C19, DK_SUP_V, dt);

    /* Jump (SOUND1) */
    inv_osc_init(&d->jump_osc, 1, DK_R38, DK_R39, DK_C26, dt);
    custom_mixer_init(&d->jump_mix, DK_R32, DK_R50, DK_R51, DK_R49, DK_C24, DK_SUP_V, dt);
    ne555_init(&d->jump_vco, 47000.0, 27000.0, 47.0e-9, DK_SUP_V, DK_SUP_V - 0.5, dt);
    rcdisc_mod_init(&d->jump_trig, DK_R32, 0.0, 0.0, DK_R31, DK_C18, DK_SUP_V, dt);
    rcdisc2_init(&d->jump_env, DK_SUP_V, 0.0, DK_R30 + DK_R29, DK_R29, DK_C17, dt);
    rcint_init(&d->jump_int, DK_R27, res_par(DK_R28, DK_R26 + DK_R25), 0.0, DK_C16, DK_SUP_V, dt);

    /* Walk (SOUND0) */
    inv_osc_init(&d->walk_osc, 2, DK_R47, DK_R48, DK_C30, dt);
    custom_mixer_init(&d->walk_mix, DK_R36, DK_R45, DK_R46, DK_R44, DK_C29, DK_SUP_V, dt);
    ne555_init(&d->walk_vco, 47000.0, 27000.0, 33.0e-9, DK_SUP_V, DK_SUP_V - 0.5, dt);
    rcdisc_mod_init(&d->walk_trig, DK_R36, DK_R18, DK_R35, DK_R17, DK_C25, DK_SUP_V, dt);
    crfilter_init(&d->walk_cr, DK_R15 + DK_R16, DK_C23, dt);

    /* Final resistor mixer (dkong_mixer_desc: 4x 47k, rF=10k, cF=100nF) */
    double g_tot = 1.0 / DK_R2 + 1.0 / DK_R24 + 1.0 / DK_R1 + 1.0 / DK_R14 + 1.0 / 10000.0;
    d->mix_r_total = 1.0 / g_tot;
    d->mix_in_gain = d->mix_r_total / 47000.0;
    d->mix_cf_exp  = 1.0 - exp(-dt / (d->mix_r_total * DK_C159));
}

void dkong_discrete_reset(DkongDiscrete *d) {
    double sr = d->sample_rate;
    dkong_discrete_init(d, sr);
}

void dkong_discrete_set_input(DkongDiscrete *d, int channel, int active) {
    uint8_t v = active ? 1u : 0u;
    switch (channel) {
        case 0:
            if (v && !d->in_walk) d->walk_triggers++;
            d->in_walk = v;
            break;
        case 1:
            if (v && !d->in_jump) d->jump_triggers++;
            d->in_jump = v;
            break;
        case 2:
            if (v && !d->in_stomp) d->stomp_triggers++;
            d->in_stomp = v;
            break;
        default:
            break;
    }
}

double dkong_discrete_step(DkongDiscrete *d, double dac_voltage) {
    /* Inverted inputs matching DISCRETE_INPUT_NOT(DS_SOUNDx_INV) */
    int s0_inv = d->in_walk  ? 0 : 1;
    int s1_inv = d->in_jump  ? 0 : 1;
    int s2_inv = d->in_stomp ? 0 : 1;

    /* 1. Stomp (DS_OUT_SOUND0) */
    double n13 = lfsr_step_stomp(&d->stomp_noise);
    double n15 = rcdisc_mod_step(&d->stomp_trig, s2_inv, 0.0);
    double n17 = rcdisc2_step(&d->stomp_env, (n15 > 0.6) ? 1 : 0);
    double n20 = diode_mix2(n17, n13);
    double out_stomp = rcint_step_type1(&d->stomp_int, n20) * (DK_R3 / (DK_R3 + DK_R4));

    /* 2. Jump (DS_OUT_SOUND1) */
    double n25 = inv_osc_step(&d->jump_osc);
    double n28 = custom_mixer_step(&d->jump_mix, s1_inv, n25);
    double n29 = ne555_step_cv(&d->jump_vco, n28);
    double n33 = rcdisc_mod_step(&d->jump_trig, s1_inv, 0.0);
    double n35 = rcdisc2_step(&d->jump_env, (n33 > 0.6) ? 1 : 0);
    double n38 = diode_mix2(n35, n29);
    double out_jump = rcint_step_type1(&d->jump_int, n38) * (DK_R25 / (DK_R26 + DK_R25));

    /* 3. Walk (DS_OUT_SOUND2) */
    double n51 = inv_osc_step(&d->walk_osc);
    double n54 = custom_mixer_step(&d->walk_mix, s0_inv, n51);
    double n55 = ne555_step_cv(&d->walk_vco, n54);
    double n60 = rcdisc_mod_step(&d->walk_trig, s0_inv, n55);
    double out_walk = crfilter_step(&d->walk_cr, n60) * (DK_R15 / (DK_R15 + DK_R16));

    /* Diagnostics peaks */
    double aw = fabs(out_walk), aj = fabs(out_jump), as = fabs(out_stomp);
    if (aw > d->peak_walk)  d->peak_walk = aw;
    if (aj > d->peak_jump)  d->peak_jump = aj;
    if (as > d->peak_stomp) d->peak_stomp = as;

    /* 4. Final resistor mixer (4x 47k, rF=10k, cF=100nF) */
    double mixed = (out_stomp + out_jump + out_walk + dac_voltage * 0.90) * d->mix_in_gain;
    d->mix_cf_state += (mixed - d->mix_cf_state) * d->mix_cf_exp;
    return d->mix_cf_state;
}

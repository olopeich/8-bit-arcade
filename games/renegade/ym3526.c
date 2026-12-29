#include "ym3526.h"

#include <math.h>
#include <string.h>

/* Clean-room Yamaha YM3526 (OPL1) synthesizer (BSD-3-Clause).
 * Internal sample rate: clock_hz / 72 (~41,666.67 Hz at 3.000 MHz).
 * Timer 1: 4 internal samples per tick (288 YM clocks).
 * Timer 2: 16 internal samples per tick (1152 YM clocks).
 */

#define EG_OFF     0u
#define EG_ATTACK  1u
#define EG_DECAY   2u
#define EG_SUSTAIN 3u
#define EG_RELEASE 4u
#define EG_MAX     511u

static uint16_t s_logsin[256];
static uint16_t s_exp[256];
static int      s_tables_init = 0;

/* Register slot offset (0..21) -> operator index (0..17), -1 = invalid */
static const int8_t s_reg_to_op[32] = {
     0,  1,  2,  3,  4,  5, -1, -1,
     6,  7,  8,  9, 10, 11, -1, -1,
    12, 13, 14, 15, 16, 17, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1
};

/* Channel -> mod/car operator indices */
static const uint8_t s_ch_mod[9] = { 0, 1, 2, 6, 7, 8, 12, 13, 14 };
static const uint8_t s_ch_car[9] = { 3, 4, 5, 9, 10, 11, 15, 16, 17 };

/* Operator index -> channel index */
static const uint8_t s_op_ch[18] = {
    0, 1, 2, 0, 1, 2,
    3, 4, 5, 3, 4, 5,
    6, 7, 8, 6, 7, 8
};

/* Multiplier * 2 table (to keep phase arithmetic integral) */
static const uint8_t s_mult2[16] = {
    1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30
};

/* Key scale level base attenuation table (16 entries indexed by fnum >> 6, in 0.75 dB units) */
static const uint8_t s_ksl_tab[16] = {
    0, 32, 40, 45, 48, 51, 53, 55, 56, 58, 59, 60, 61, 62, 63, 64
};

/* KSL shift by reg value (0=off, 1=3.0dB/oct, 2=1.5dB/oct, 3=6dB/oct) */
static const uint8_t s_ksl_shift[4] = { 8, 1, 2, 0 };

/* Sustain level mapping (0..15 -> 9-bit attenuation) */
static const uint16_t s_sl_tab[16] = {
    0, 16, 32, 48, 64, 80, 96, 112,
    128, 144, 160, 176, 192, 208, 224, 496
};

/* Vibrato depth table in 1/1024ths of fnum (8 phases) */
static const int8_t s_vib_tab[8] = { 0, 1, 2, 1, 0, -1, -2, -1 };

/* Envelope counter increment table (16 rates x 8 sub-steps) */
static const uint8_t s_eg_inc[19][8] = {
    { 0,0,0,0,0,0,0,0 }, /* 0 */
    { 0,1,0,1,0,1,0,1 }, /* 1 */
    { 0,1,0,1,1,1,0,1 }, /* 2 */
    { 0,1,1,1,0,1,1,1 }, /* 3 */
    { 0,1,1,1,1,1,1,1 }, /* 4 */
    { 1,1,1,1,1,1,1,1 }, /* 5 */
    { 1,1,1,2,1,1,1,2 }, /* 6 */
    { 1,1,2,1,1,2,1,2 }, /* 7 */
    { 1,2,1,2,1,2,1,2 }, /* 8 */
    { 1,2,2,2,1,2,2,2 }, /* 9 */
    { 2,2,2,2,2,2,2,2 }, /* 10 */
    { 2,2,2,4,2,2,2,4 }, /* 11 */
    { 2,2,4,2,2,4,2,4 }, /* 12 */
    { 2,4,2,4,2,4,2,4 }, /* 13 */
    { 4,4,4,4,4,4,4,4 }, /* 14 */
    { 4,4,4,8,4,4,4,8 }, /* 15 */
    { 8,8,8,8,8,8,8,8 }, /* 16 */
    { 8,8,8,8,8,8,8,8 }, /* 17 */
    { 8,8,8,8,8,8,8,8 }, /* 18 */
};

static void init_tables(void) {
    if (s_tables_init) {
        return;
    }
    const double pi = 3.14159265358979323846;
    for (int i = 0; i < 256; i++) {
        double s = sin((i + 0.5) * pi / 512.0);
        double l = -log(s) / log(2.0) * 256.0;
        s_logsin[i] = (uint16_t)(l + 0.5);

        double e = pow(2.0, (double)(255 - i) / 256.0) * 1024.0;
        s_exp[i] = (uint16_t)(e + 0.5);
    }
    s_tables_init = 1;
}

static inline int32_t opl_exp_lookup(uint32_t val) {
    /* val is 12-bit unsigned log attenuation (0..4095) */
    if (val >= 0x1800u) {
        return 0;
    }
    uint32_t frac = val & 0xFFu;
    uint32_t exp  = val >> 8;
    return (int32_t)(((uint32_t)s_exp[frac] << 1) >> exp);
}

static inline int32_t opl_sine(uint32_t phase10, uint32_t atten_9bit) {
    uint32_t idx = phase10 & 0x3FFu;
    uint32_t neg = idx & 0x200u;
    uint32_t q   = (idx & 0x100u) ? (0xFFu - (idx & 0xFFu)) : (idx & 0xFFu);
    uint32_t logval = (uint32_t)s_logsin[q] + (atten_9bit << 3);
    int32_t amp = opl_exp_lookup(logval);
    return neg ? -amp : amp;
}

static void update_status_irq(Ym3526 *ym) {
    uint8_t flags = (uint8_t)(ym->status & 0x60u);
    if (flags != 0u) {
        ym->status = (uint8_t)(flags | 0x80u);
    } else {
        ym->status = 0u;
    }
}

static void op_key_change(Ym3526Op *op, uint8_t bit, int on) {
    uint8_t prev = op->key_on;
    if (on) {
        op->key_on |= bit;
        if (!prev) {
            op->phase = 0u;
            if (op->ar >= 15u) {
                op->eg_level = 0u;
                op->eg_state = EG_DECAY;
            } else {
                op->eg_state = EG_ATTACK;
            }
        }
    } else {
        op->key_on &= (uint8_t)~bit;
        if (prev && !op->key_on) {
            if (op->eg_state != EG_OFF) {
                op->eg_state = EG_RELEASE;
            }
        }
    }
}

void ym3526_init(Ym3526 *ym, uint32_t clock_hz) {
    init_tables();
    memset(ym, 0, sizeof(*ym));
    ym->clock_hz = clock_hz ? clock_hz : 3000000u;
    ym->noise_lfsr = 1u;
    for (int i = 0; i < 18; i++) {
        ym->op[i].eg_state = EG_OFF;
        ym->op[i].eg_level = EG_MAX;
    }
}

void ym3526_reset(Ym3526 *ym) {
    uint32_t clk = ym->clock_hz;
    ym3526_init(ym, clk);
}

void ym3526_write_addr(Ym3526 *ym, uint8_t addr) {
    ym->addr_latch = addr;
}

static void update_rhythm_keys(Ym3526 *ym, uint8_t bits) {
    ym->rhythm_bits = bits;
    if (!ym->rhythm_en) {
        op_key_change(&ym->op[12], 0x02u, 0);
        op_key_change(&ym->op[15], 0x02u, 0);
        op_key_change(&ym->op[13], 0x02u, 0);
        op_key_change(&ym->op[14], 0x02u, 0);
        op_key_change(&ym->op[16], 0x02u, 0);
        op_key_change(&ym->op[17], 0x02u, 0);
        return;
    }
    op_key_change(&ym->op[12], 0x02u, (bits & 0x10u) != 0); /* BD mod */
    op_key_change(&ym->op[15], 0x02u, (bits & 0x10u) != 0); /* BD car */
    op_key_change(&ym->op[16], 0x02u, (bits & 0x08u) != 0); /* SD */
    op_key_change(&ym->op[14], 0x02u, (bits & 0x04u) != 0); /* TOM */
    op_key_change(&ym->op[17], 0x02u, (bits & 0x02u) != 0); /* TC */
    op_key_change(&ym->op[13], 0x02u, (bits & 0x01u) != 0); /* HH */
}

void ym3526_write_data(Ym3526 *ym, uint8_t val) {
    uint8_t reg = ym->addr_latch;
    ym->regs[reg] = val;

    if (reg == 0x02u) {
        ym->t1_preset = val;
        return;
    }
    if (reg == 0x03u) {
        ym->t2_preset = val;
        return;
    }
    if (reg == 0x04u) {
        if (val & 0x80u) {
            ym->status = 0u;
            return;
        }
        ym->t1_mask = (val & 0x40u) ? 1u : 0u;
        ym->t2_mask = (val & 0x20u) ? 1u : 0u;
        if (ym->t1_mask) ym->status &= (uint8_t)~0x40u;
        if (ym->t2_mask) ym->status &= (uint8_t)~0x20u;
        if ((val & 0x01u) && !ym->t1_run) {
            ym->t1_val = ym->t1_preset;
            ym->t1_sub = 0u;
        }
        if ((val & 0x02u) && !ym->t2_run) {
            ym->t2_val = ym->t2_preset;
            ym->t2_sub = 0u;
        }
        ym->t1_run = (val & 0x01u) ? 1u : 0u;
        ym->t2_run = (val & 0x02u) ? 1u : 0u;
        update_status_irq(ym);
        return;
    }
    if (reg == 0xBDu) {
        ym->am_depth    = (val & 0x80u) ? 1u : 0u;
        ym->vib_depth   = (val & 0x40u) ? 1u : 0u;
        ym->rhythm_en   = (val & 0x20u) ? 1u : 0u;
        update_rhythm_keys(ym, (uint8_t)(val & 0x1Fu));
        return;
    }

    if (reg >= 0x20u && reg <= 0x35u) {
        int8_t idx = s_reg_to_op[reg - 0x20u];
        if (idx >= 0) {
            Ym3526Op *op = &ym->op[idx];
            op->am   = (val & 0x80u) ? 1u : 0u;
            op->vib  = (val & 0x40u) ? 1u : 0u;
            op->egt  = (val & 0x20u) ? 1u : 0u;
            op->ksr  = (val & 0x10u) ? 1u : 0u;
            op->mult = (uint8_t)(val & 0x0Fu);
        }
        return;
    }
    if (reg >= 0x40u && reg <= 0x55u) {
        int8_t idx = s_reg_to_op[reg - 0x40u];
        if (idx >= 0) {
            Ym3526Op *op = &ym->op[idx];
            op->ksl = (uint8_t)((val >> 6) & 3u);
            op->tl  = (uint8_t)(val & 0x3Fu);
        }
        return;
    }
    if (reg >= 0x60u && reg <= 0x75u) {
        int8_t idx = s_reg_to_op[reg - 0x60u];
        if (idx >= 0) {
            Ym3526Op *op = &ym->op[idx];
            op->ar = (uint8_t)((val >> 4) & 0x0Fu);
            op->dr = (uint8_t)(val & 0x0Fu);
        }
        return;
    }
    if (reg >= 0x80u && reg <= 0x95u) {
        int8_t idx = s_reg_to_op[reg - 0x80u];
        if (idx >= 0) {
            Ym3526Op *op = &ym->op[idx];
            op->sl = (uint8_t)((val >> 4) & 0x0Fu);
            op->rr = (uint8_t)(val & 0x0Fu);
        }
        return;
    }
    if (reg >= 0xA0u && reg <= 0xA8u) {
        int c = (int)(reg - 0xA0u);
        ym->ch[c].fnum = (uint16_t)((ym->ch[c].fnum & 0x300u) | val);
        return;
    }
    if (reg >= 0xB0u && reg <= 0xB8u) {
        int c = (int)(reg - 0xB0u);
        ym->ch[c].fnum  = (uint16_t)((ym->ch[c].fnum & 0xFFu) | (((uint16_t)val & 3u) << 8));
        ym->ch[c].block = (uint8_t)((val >> 2) & 7u);
        ym->ch[c].kon   = (val & 0x20u) ? 1u : 0u;
        op_key_change(&ym->op[s_ch_mod[c]], 0x01u, ym->ch[c].kon != 0);
        op_key_change(&ym->op[s_ch_car[c]], 0x01u, ym->ch[c].kon != 0);
        return;
    }
    if (reg >= 0xC0u && reg <= 0xC8u) {
        int c = (int)(reg - 0xC0u);
        ym->ch[c].fb  = (uint8_t)((val >> 1) & 7u);
        ym->ch[c].cnt = (uint8_t)(val & 1u);
        return;
    }
}

uint8_t ym3526_read_status(const Ym3526 *ym) {
    return ym->status;
}

int ym3526_irq_active(const Ym3526 *ym) {
    return (ym->status & 0x80u) ? 1 : 0;
}

static uint32_t op_ksl_atten(const Ym3526Op *op, const Ym3526Ch *ch) {
    if (op->ksl == 0u) {
        return 0u;
    }
    int32_t v = (int32_t)s_ksl_tab[(ch->fnum >> 6) & 0x0Fu] - (int32_t)(8 * (7 - ch->block));
    if (v <= 0) {
        return 0u;
    }
    return (uint32_t)(v << (3 - s_ksl_shift[op->ksl])) >> 1; /* 9-bit attenuation units */
}

static uint32_t op_eff_rate(const Ym3526Op *op, const Ym3526Ch *ch, uint8_t base_rate) {
    if (base_rate == 0u) {
        return 0u;
    }
    uint32_t kcode = ((uint32_t)ch->block << 1) | ((ch->fnum >> 9) & 1u);
    uint32_t rof   = op->ksr ? kcode : (kcode >> 2);
    uint32_t r     = (uint32_t)base_rate * 4u + rof;
    return (r > 63u) ? 63u : r;
}

static void step_envelope(Ym3526 *ym) {
    ym->eg_cnt++;
    for (int i = 0; i < 18; i++) {
        Ym3526Op *op = &ym->op[i];
        if (op->eg_state == EG_OFF) {
            continue;
        }
        const Ym3526Ch *ch = &ym->ch[s_op_ch[i]];
        uint8_t br = 0u;
        if (op->eg_state == EG_ATTACK)      br = op->ar;
        else if (op->eg_state == EG_DECAY)  br = op->dr;
        else if (op->eg_state == EG_SUSTAIN) br = op->egt ? 0u : op->rr;
        else if (op->eg_state == EG_RELEASE) br = op->rr;

        uint32_t rate = op_eff_rate(op, ch, br);
        if (rate == 0u) {
            continue;
        }
        int32_t shift = (rate < 48u) ? (12 - (int32_t)(rate >> 2)) : 0;
        if (shift > 0 && (ym->eg_cnt & ((1u << shift) - 1u)) != 0u) {
            continue;
        }
        uint32_t sub = (ym->eg_cnt >> shift) & 7u;
        uint32_t row = (rate < 48u) ? (1u + (rate & 3u)) : (rate - 43u);
        if (row > 16u) row = 16u;
        uint32_t inc = s_eg_inc[row][sub];
        if (inc == 0u) {
            continue;
        }

        if (op->eg_state == EG_ATTACK) {
            uint32_t step = (uint32_t)op->eg_level * inc;
            if (rate >= 60u) {
                op->eg_level = 0u;
            } else {
                uint32_t dec = (step >> 4) + 1u;
                op->eg_level = (dec >= op->eg_level) ? 0u : (uint16_t)(op->eg_level - dec);
            }
            if (op->eg_level == 0u) {
                op->eg_state = EG_DECAY;
            }
        } else if (op->eg_state == EG_DECAY) {
            uint16_t sl_lvl = s_sl_tab[op->sl];
            uint32_t nxt = (uint32_t)op->eg_level + inc;
            if (nxt >= sl_lvl) {
                op->eg_level = sl_lvl;
                op->eg_state = EG_SUSTAIN;
            } else {
                op->eg_level = (uint16_t)nxt;
            }
        } else {
            uint32_t nxt = (uint32_t)op->eg_level + inc;
            if (nxt >= EG_MAX) {
                op->eg_level = EG_MAX;
                op->eg_state = EG_OFF;
            } else {
                op->eg_level = (uint16_t)nxt;
            }
        }
    }
}

static inline void step_timers(Ym3526 *ym) {
    ym->timer_sub = (ym->timer_sub + 1u) & 0x0Fu;
    if ((ym->timer_sub & 3u) == 0u && ym->t1_run) {
        ym->t1_val++;
        if (ym->t1_val == 0u) {
            ym->t1_val = ym->t1_preset;
            if (!ym->t1_mask) {
                ym->status |= 0x40u;
                update_status_irq(ym);
            }
        }
    }
    if (ym->timer_sub == 0u && ym->t2_run) {
        ym->t2_val++;
        if (ym->t2_val == 0u) {
            ym->t2_val = ym->t2_preset;
            if (!ym->t2_mask) {
                ym->status |= 0x20u;
                update_status_irq(ym);
            }
        }
    }
}

static inline uint32_t op_total_atten(const Ym3526 *ym, const Ym3526Op *op, const Ym3526Ch *ch, uint32_t am_val) {
    (void)ym;
    uint32_t a = (uint32_t)op->eg_level + ((uint32_t)op->tl << 2) + op_ksl_atten(op, ch);
    if (op->am) {
        a += am_val;
    }
    return (a > EG_MAX) ? EG_MAX : a;
}

static inline void op_step_phase(Ym3526Op *op, const Ym3526Ch *ch, int32_t vib_step) {
    uint32_t fnum = ch->fnum;
    if (op->vib) {
        int32_t df = ((int32_t)(fnum >> 7) * vib_step) >> 1;
        fnum = (uint32_t)((int32_t)fnum + df);
    }
    uint32_t inc = (fnum << ch->block) >> 1;
    inc = (inc * s_mult2[op->mult]) >> 1;
    op->phase = (op->phase + inc) & 0xFFFFFu;
}

int16_t ym3526_step_sample(Ym3526 *ym) {
    step_timers(ym);
    step_envelope(ym);

    /* LFO AM (triangle wave ~3.7 Hz) & VIB (~6.4 Hz) */
    ym->lfo_am_cnt  = (ym->lfo_am_cnt + 1u) & 0x3FFFu;
    ym->lfo_vib_cnt = (ym->lfo_vib_cnt + 1u) & 0x1FFFu;
    uint32_t am_raw = (ym->lfo_am_cnt >> 6) & 0xFFu;
    if (am_raw > 127u) am_raw = 255u - am_raw;
    uint32_t am_val = ym->am_depth ? (am_raw >> 2) : (am_raw >> 4);
    int32_t vib_step = s_vib_tab[(ym->lfo_vib_cnt >> 10) & 7u];
    if (ym->vib_depth) vib_step <<= 1;

    /* 23-bit LFSR noise */
    uint32_t nb = (ym->noise_lfsr ^ (ym->noise_lfsr >> 14) ^ (ym->noise_lfsr >> 15) ^ (ym->noise_lfsr >> 22)) & 1u;
    ym->noise_lfsr = (ym->noise_lfsr >> 1) | (nb << 22);
    uint32_t noise_bit = ym->noise_lfsr & 1u;

    /* Advance all 18 operator phases */
    for (int c = 0; c < 9; c++) {
        op_step_phase(&ym->op[s_ch_mod[c]], &ym->ch[c], vib_step);
        op_step_phase(&ym->op[s_ch_car[c]], &ym->ch[c], vib_step);
    }

    int32_t mix = 0;
    int fm_channels = ym->rhythm_en ? 6 : 9;

    for (int c = 0; c < fm_channels; c++) {
        Ym3526Ch *ch  = &ym->ch[c];
        Ym3526Op *mod = &ym->op[s_ch_mod[c]];
        Ym3526Op *car = &ym->op[s_ch_car[c]];

        int32_t fb_mod = 0;
        if (ch->fb) {
            fb_mod = (mod->prev_out + mod->out) >> (9 - ch->fb);
        }
        uint32_t mod_ph = (mod->phase >> 10) + (uint32_t)fb_mod;
        int32_t mod_out = opl_sine(mod_ph, op_total_atten(ym, mod, ch, am_val));
        mod->prev_out = mod->out;
        mod->out = (int16_t)mod_out;

        if (ch->cnt) {
            int32_t car_out = opl_sine(car->phase >> 10, op_total_atten(ym, car, ch, am_val));
            mix += mod_out + car_out;
        } else {
            uint32_t car_ph = (car->phase >> 10) + (uint32_t)(mod_out >> 1);
            int32_t car_out = opl_sine(car_ph, op_total_atten(ym, car, ch, am_val));
            mix += car_out;
        }
    }

    if (ym->rhythm_en) {
        /* Bass Drum (ch 6: ops 12/15) */
        Ym3526Ch *ch6 = &ym->ch[6];
        Ym3526Op *op12 = &ym->op[12], *op15 = &ym->op[15];
        int32_t fb6 = ch6->fb ? ((op12->prev_out + op12->out) >> (9 - ch6->fb)) : 0;
        int32_t m6 = opl_sine((op12->phase >> 10) + (uint32_t)fb6, op_total_atten(ym, op12, ch6, am_val));
        op12->prev_out = op12->out;
        op12->out = (int16_t)m6;
        uint32_t bd_ph = ch6->cnt ? (op15->phase >> 10) : ((op15->phase >> 10) + (uint32_t)(m6 >> 1));
        mix += opl_sine(bd_ph, op_total_atten(ym, op15, ch6, am_val)) * 2;

        /* Hi-Hat (op 13) & Top Cymbal (op 17) phase bit combo */
        Ym3526Op *op13 = &ym->op[13], *op17 = &ym->op[17];
        uint32_t hh_p = op13->phase >> 10;
        uint32_t tc_p = op17->phase >> 10;
        uint32_t bit = ((((hh_p >> 2) ^ (hh_p >> 7)) & 1u) | ((hh_p >> 3) & 1u) | (((tc_p >> 5) ^ (tc_p >> 3)) & 1u)) & 1u;

        /* HH */
        uint32_t hh_ph = bit ? (noise_bit ? 0xD0u : 0x234u) : (noise_bit ? 0x34u : 0x2D0u);
        mix += opl_sine(hh_ph, op_total_atten(ym, op13, &ym->ch[7], am_val)) * 2;

        /* SD (op 16) */
        Ym3526Op *op16 = &ym->op[16];
        uint32_t sd_ph = (((hh_p >> 8) & 1u) ? 0x100u : 0x000u) ^ (noise_bit ? 0x100u : 0x000u);
        mix += opl_sine(sd_ph, op_total_atten(ym, op16, &ym->ch[7], am_val)) * 2;

        /* TOM (op 14) */
        Ym3526Op *op14 = &ym->op[14];
        mix += opl_sine(op14->phase >> 10, op_total_atten(ym, op14, &ym->ch[8], am_val)) * 2;

        /* TC (op 17) */
        uint32_t tc_ph = bit ? 0x300u : 0x100u;
        mix += opl_sine(tc_ph, op_total_atten(ym, op17, &ym->ch[8], am_val)) * 2;
    }

    /* Scale 9-channel OPL output into signed 16-bit */
    int32_t s = mix << 1;
    if (s > 32767)  s = 32767;
    if (s < -32768) s = -32768;
    ym->last_sample = (int16_t)s;
    return ym->last_sample;
}

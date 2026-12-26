#include "ym2151.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

enum {
    EG_ATTACK  = 0,
    EG_DECAY   = 1,
    EG_SUSTAIN = 2,
    EG_RELEASE = 3
};

static uint16_t s_log_sin[256];       /* Quarter-wave log-sin table (4.8 fixed attenuation) */
static uint16_t s_exp_tbl[256];       /* 2^(-x/256) scaled to 0..2047 */
static uint32_t s_opm_phase_step[768]; /* OPM octave-7 phase steps (12 semitones x 64 fracs) */
static int16_t  s_lfo_wave[4][256];   /* Low 8 bits = unsigned AM, high 8 bits = signed PM */
static int      s_tables_ready = 0;

/* Exact ymfm_fm.ipp:147-165 EG attenuation increment table */
static const uint32_t s_eg_inc[64] = {
    0x00000000u, 0x00000000u, 0x10101010u, 0x10101010u,
    0x10101010u, 0x10101010u, 0x11101110u, 0x11101110u,
    0x10101010u, 0x10111010u, 0x11101110u, 0x11111110u,
    0x10101010u, 0x10111010u, 0x11101110u, 0x11111110u,
    0x10101010u, 0x10111010u, 0x11101110u, 0x11111110u,
    0x10101010u, 0x10111010u, 0x11101110u, 0x11111110u,
    0x10101010u, 0x10111010u, 0x11101110u, 0x11111110u,
    0x10101010u, 0x10111010u, 0x11101110u, 0x11111110u,
    0x10101010u, 0x10111010u, 0x11101110u, 0x11111110u,
    0x10101010u, 0x10111010u, 0x11101110u, 0x11111110u,
    0x10101010u, 0x10111010u, 0x11101110u, 0x11111110u,
    0x10101010u, 0x10111010u, 0x11101110u, 0x11111110u,
    0x11111111u, 0x21112111u, 0x21212121u, 0x22212221u,
    0x22222222u, 0x42224222u, 0x42424242u, 0x44424442u,
    0x44444444u, 0x84448444u, 0x84848484u, 0x88848884u,
    0x88888888u, 0x88888888u, 0x88888888u, 0x88888888u
};

/* Exact ymfm_fm.ipp:181-191 detune adjustment table */
static const uint8_t s_detune[32][4] = {
    { 0, 0,  1,  2 }, { 0, 0,  1,  2 }, { 0, 0,  1,  2 }, { 0, 0,  1,  2 },
    { 0, 1,  2,  2 }, { 0, 1,  2,  3 }, { 0, 1,  2,  3 }, { 0, 1,  2,  3 },
    { 0, 1,  2,  4 }, { 0, 1,  3,  4 }, { 0, 1,  3,  4 }, { 0, 1,  3,  5 },
    { 0, 2,  4,  5 }, { 0, 2,  4,  6 }, { 0, 2,  4,  6 }, { 0, 2,  5,  7 },
    { 0, 2,  5,  8 }, { 0, 3,  6,  8 }, { 0, 3,  6,  9 }, { 0, 3,  7, 10 },
    { 0, 4,  8, 11 }, { 0, 4,  8, 12 }, { 0, 4,  9, 13 }, { 0, 5, 10, 14 },
    { 0, 5, 11, 16 }, { 0, 6, 12, 17 }, { 0, 6, 13, 19 }, { 0, 7, 14, 20 },
    { 0, 8, 16, 22 }, { 0, 8, 16, 22 }, { 0, 8, 16, 22 }, { 0, 8, 16, 22 }
};

/* Exact ymfm_opm.cpp:128-135 operator register offset mapping (slots 0..3) */
static const uint8_t s_op_reg_off[4] = { 0u, 16u, 8u, 24u };

/* Exact ymfm_opm.cpp:318 coarse detune2 delta in 1/64ths of a semitone */
static const int16_t s_detune2_delta[4] = {
    0, (600 * 64 + 50) / 100, (781 * 64 + 50) / 100, (950 * 64 + 50) / 100
};

/* Algorithm routing table (matches ymfm_fm.ipp:1019-1028) */
#define ALG(op2in, op3in, op4in, op1out, op2out, op3out) \
    ((uint16_t)((op2in) | ((op3in) << 1) | ((op4in) << 4) | \
                ((op1out) << 7) | ((op2out) << 8) | ((op3out) << 9)))
static const uint16_t s_alg[8] = {
    ALG(1, 2, 3, 0, 0, 0), /* 0: O1->O2->O3->O4 */
    ALG(0, 5, 3, 0, 0, 0), /* 1: (O1+O2)->O3->O4 */
    ALG(0, 2, 6, 0, 0, 0), /* 2: (O1+(O2->O3))->O4 */
    ALG(1, 0, 7, 0, 0, 0), /* 3: ((O1->O2)+O3)->O4 */
    ALG(1, 0, 3, 0, 1, 0), /* 4: (O1->O2)+(O3->O4) */
    ALG(1, 1, 1, 0, 1, 1), /* 5: O1->(O2+O3+O4) */
    ALG(1, 0, 0, 0, 1, 1), /* 6: (O1->O2)+O3+O4 */
    ALG(0, 0, 0, 1, 1, 1)  /* 7: O1+O2+O3+O4 */
};

void ym2151_init_tables(void) {
    if (s_tables_ready) {
        return;
    }
    for (int i = 0; i < 256; i++) {
        double s = sin((double)(2 * i + 1) * M_PI / 1024.0);
        double log_val = -log(s) / log(2.0);
        int q = (int)(log_val * 256.0 + 0.5);
        if (q > 0x1FFF) q = 0x1FFF;
        s_log_sin[i] = (uint16_t)q;

        double e = pow(2.0, -(double)(2 * i + 1) / 512.0);
        int v = (int)(e * 2048.0 + 0.5);
        if (v > 2047) v = 2047;
        s_exp_tbl[i] = (uint16_t)v;
    }
    /* Exact OPM octave-7 phase steps matching ymfm_fm.ipp (base 41568 = C#7) */
    for (int i = 0; i < 768; i++) {
        s_opm_phase_step[i] = (uint32_t)(41568.0 * pow(2.0, (double)i / 768.0) + 0.5);
    }
    /* LFO waveforms matching ymfm_opm.cpp:59-78 */
    for (int i = 0; i < 256; i++) {
        uint8_t am, pm;

        /* 0: sawtooth */
        am = (uint8_t)(i ^ 0xFF);
        pm = (uint8_t)i;
        s_lfo_wave[0][i] = (int16_t)(am | ((uint16_t)pm << 8));

        /* 1: square */
        am = (i & 0x80) ? 0u : 0xFFu;
        pm = (uint8_t)(am ^ 0x80u);
        s_lfo_wave[1][i] = (int16_t)(am | ((uint16_t)pm << 8));

        /* 2: triangle */
        am = (uint8_t)((i & 0x80) ? (i << 1) : ((i ^ 0xFF) << 1));
        pm = (uint8_t)((i & 0x40) ? am : ~am);
        s_lfo_wave[2][i] = (int16_t)(am | ((uint16_t)pm << 8));

        /* 3: noise (populated dynamically in clock_noise_and_lfo) */
        s_lfo_wave[3][i] = 0;
    }
    s_tables_ready = 1;
}

static inline uint32_t eff_rate(uint32_t base_rate, uint32_t ksrval) {
    if (base_rate == 0u) {
        return 0u;
    }
    uint32_t r = base_rate + ksrval;
    return (r > 63u) ? 63u : r;
}

static inline uint32_t opm_ch_block_freq(const Ym2151 *y, int ch) {
    return ((uint32_t)(y->regs[0x28 + ch] & 0x7Fu) << 6)
         | ((uint32_t)(y->regs[0x30 + ch] >> 2) & 0x3Fu);
}

static inline uint32_t opm_key_code_to_phase_step(uint32_t block_freq, int32_t delta) {
    uint32_t block = (block_freq >> 10) & 7u;
    uint32_t adjusted_code = ((block_freq >> 6) & 0x0Fu) - ((block_freq >> 8) & 0x03u);
    int32_t eff_freq = (int32_t)((adjusted_code << 6) | (block_freq & 0x3Fu)) + delta;

    if ((uint32_t)eff_freq >= 768u) {
        if (eff_freq < 0) {
            eff_freq += 768;
            if (block-- == 0u) {
                return s_opm_phase_step[0] >> 7;
            }
        } else {
            eff_freq -= 768;
            if (eff_freq >= 768) {
                block++;
                eff_freq -= 768;
            }
            if (block++ >= 7u) {
                return s_opm_phase_step[767];
            }
        }
    }
    return s_opm_phase_step[eff_freq] >> (block ^ 7u);
}

static inline uint32_t op_phase_step(const Ym2151 *y, int ch, int slot, int32_t lfo_raw_pm) {
    uint8_t opoff = (uint8_t)(ch + s_op_reg_off[slot]);
    uint32_t bf = opm_ch_block_freq(y, ch);
    uint32_t keycode = (bf >> 8) & 0x1Fu;

    uint32_t dt1 = (y->regs[0x40 + opoff] >> 4) & 7u;
    int32_t dt1_adj = (int32_t)s_detune[keycode][dt1 & 3u];
    if (dt1 & 4u) {
        dt1_adj = -dt1_adj;
    }

    uint32_t dt2 = (y->regs[0xC0 + opoff] >> 6) & 3u;
    int32_t delta = (int32_t)s_detune2_delta[dt2];

    uint32_t pms = (y->regs[0x38 + ch] >> 4) & 7u;
    if (pms != 0u) {
        if (pms < 6u) {
            delta += lfo_raw_pm >> (6u - pms);
        } else {
            delta += (int32_t)((uint32_t)lfo_raw_pm << (pms - 5u));
        }
    }

    uint32_t pstep = opm_key_code_to_phase_step(bf, delta);
    pstep = (uint32_t)((int32_t)pstep + dt1_adj);

    uint32_t mul = (uint32_t)(y->regs[0x40 + opoff] & 0x0Fu) * 2u;
    if (mul == 0u) {
        mul = 1u;
    }
    return (pstep * mul) >> 1;
}

static inline uint32_t op_eg_rate(const Ym2151 *y, int ch, int slot, uint8_t env_state) {
    uint8_t opoff = (uint8_t)(ch + s_op_reg_off[slot]);
    uint32_t bf = opm_ch_block_freq(y, ch);
    uint32_t keycode = (bf >> 8) & 0x1Fu;
    uint32_t ks = (y->regs[0x80 + opoff] >> 6) & 3u;
    uint32_t ksrval = keycode >> (ks ^ 3u);
    uint32_t raw;
    switch (env_state) {
        case EG_ATTACK:  raw = (uint32_t)(y->regs[0x80 + opoff] & 0x1Fu) * 2u; break;
        case EG_DECAY:   raw = (uint32_t)(y->regs[0xA0 + opoff] & 0x1Fu) * 2u; break;
        case EG_SUSTAIN: raw = (uint32_t)(y->regs[0xC0 + opoff] & 0x1Fu) * 2u; break;
        default:         raw = (uint32_t)(y->regs[0xE0 + opoff] & 0x0Fu) * 4u + 2u; break;
    }
    return eff_rate(raw, ksrval);
}

static inline uint32_t lfo_am_offset(const Ym2151 *y, int ch) {
    uint32_t ams = y->regs[0x38 + ch] & 3u;
    if (ams == 0u) {
        return 0u;
    }
    return (uint32_t)y->lfo_am << (ams - 1u);
}

static inline int32_t op_eval_wave(uint32_t phase_10bit, uint32_t att_10bit) {
    uint32_t idx = phase_10bit & 0x3FFu;
    uint32_t sin_idx = idx & 0xFFu;
    if (idx & 0x100u) {
        sin_idx ^= 0xFFu;
    }
    uint32_t total_att = (uint32_t)s_log_sin[sin_idx] + (att_10bit << 2);
    uint32_t shift = total_att >> 8;
    int32_t val;
    if (shift >= 13u) {
        val = 0;
    } else {
        uint32_t mant = (uint32_t)s_exp_tbl[total_att & 0xFFu] << 2;
        val = (int32_t)(mant >> shift);
    }
    return (idx & 0x200u) ? -val : val;
}

static inline uint32_t op_env_att(const Ym2151 *y, int ch, int slot, uint32_t am_off) {
    uint8_t opoff = (uint8_t)(ch + s_op_reg_off[slot]);
    uint32_t tl = (uint32_t)(y->regs[0x60 + opoff] & 0x7Fu) << 3;
    uint32_t att = (uint32_t)y->ch[ch].op[slot].env_att + tl;
    if (y->regs[0xA0 + opoff] & 0x80u) {
        att += am_off;
    }
    return (att > 0x3FFu) ? 0x3FFu : att;
}

static inline int32_t op_compute(const Ym2151 *y, int ch, int slot, uint32_t phase_10bit, uint32_t am_off) {
    const Ym2151Op *op = &y->ch[ch].op[slot];
    if (op->env_att > 0x380u) {
        return 0;
    }
    return op_eval_wave(phase_10bit, op_env_att(y, ch, slot, am_off));
}

static inline int32_t op_compute_noise(const Ym2151 *y, int ch, int slot, uint32_t am_off) {
    uint32_t att = op_env_att(y, ch, slot, am_off);
    int32_t res = (int32_t)((att ^ 0x3FFu) << 1);
    return (y->noise_state & 1u) ? -res : res;
}

static void op_keyon(Ym2151 *y, int ch, int slot, uint8_t on) {
    Ym2151Op *op = &y->ch[ch].op[slot];
    if (op->key_state == on) {
        return;
    }
    op->key_state = on;
    if (on) {
        op->phase = 0u;
        op->env_state = EG_ATTACK;
        uint32_t ar = op_eg_rate(y, ch, slot, EG_ATTACK);
        if (ar >= 62u) {
            op->env_att = 0u;
        }
        y->key_ons++;
    } else {
        op->env_state = EG_RELEASE;
    }
}

static void trigger_csm(Ym2151 *y) {
    for (int ch = 0; ch < 8; ch++) {
        for (int s = 0; s < 4; s++) {
            Ym2151Op *op = &y->ch[ch].op[s];
            if (!op->key_state) {
                op->phase = 0u;
                op->env_state = EG_ATTACK;
                uint32_t ar = op_eg_rate(y, ch, s, EG_ATTACK);
                if (ar >= 62u) {
                    op->env_att = 0u;
                }
            }
        }
    }
}

void ym2151_reset(Ym2151 *y) {
    ym2151_init_tables();
    memset(y, 0, sizeof(*y));
    y->noise_lfsr = 1u;
    /* Enable L+R panning on all 8 channels by default (ymfm_opm.cpp:91-92) */
    for (int ch = 0; ch < 8; ch++) {
        y->regs[0x20 + ch] = 0xC0u;
        for (int s = 0; s < 4; s++) {
            y->ch[ch].op[s].env_att = 0x3FFu;
            y->ch[ch].op[s].env_state = EG_RELEASE;
        }
    }
}

uint8_t ym2151_read(const Ym2151 *y, uint8_t offset) {
    if (offset & 1u) {
        return (uint8_t)(y->status & 0x03u);
    }
    return 0xFFu;
}

void ym2151_write(Ym2151 *y, uint8_t offset, uint8_t data) {
    if ((offset & 1u) == 0u) {
        y->addr = data;
        return;
    }
    uint8_t reg = y->addr;
    y->reg_writes++;

    /* 0x19 bit 7 redirects PM depth to internal reg 0x1A */
    if (reg == 0x19u) {
        y->regs[(data & 0x80u) ? 0x1Au : 0x19u] = (uint8_t)(data & 0x7Fu);
        return;
    }
    if (reg == 0x1Au) {
        return;
    }

    if (reg == 0x14u) {
        uint8_t old_mode = y->regs[0x14];
        y->regs[0x14] = data;
        if (!(old_mode & 0x01u) && (data & 0x01u)) {
            y->timer_a_cnt = 0u;
        }
        if (!(old_mode & 0x02u) && (data & 0x02u)) {
            y->timer_b_cnt = 0u;
            y->timer_b_sub = 0u;
        }
        if (data & 0x10u) y->status &= (uint8_t)~0x01u;
        if (data & 0x20u) y->status &= (uint8_t)~0x02u;
        return;
    }

    y->regs[reg] = data;

    if (reg == 0x08u) {
        int ch = data & 7;
        op_keyon(y, ch, 0, (uint8_t)((data >> 3) & 1u));
        op_keyon(y, ch, 1, (uint8_t)((data >> 4) & 1u));
        op_keyon(y, ch, 2, (uint8_t)((data >> 5) & 1u));
        op_keyon(y, ch, 3, (uint8_t)((data >> 6) & 1u));
    }
}

static int32_t clock_noise_and_lfo(Ym2151 *y) {
    uint32_t freq = (uint32_t)((y->regs[0x0F] & 0x1Fu) ^ 0x1Fu);
    for (int rep = 0; rep < 2; rep++) {
        y->noise_lfsr <<= 1;
        y->noise_lfsr |= (((y->noise_lfsr >> 17) ^ (y->noise_lfsr >> 14) ^ 1u) & 1u);
        if (y->noise_counter++ >= freq) {
            y->noise_counter = 0u;
            y->noise_state = (uint8_t)((y->noise_lfsr >> 17) & 1u);
        }
    }

    uint32_t rate = y->regs[0x18];
    y->lfo_counter += (0x10u | (rate & 0x0Fu)) << (rate >> 4);
    if (y->regs[0x01] & 0x02u) {
        y->lfo_counter = 0u;
    }
    uint32_t lfo = (y->lfo_counter >> 22) & 0xFFu;
    uint32_t lfo_noise = (y->noise_lfsr >> 17) & 0xFFu;
    s_lfo_wave[3][(lfo + 1u) & 0xFFu] = (int16_t)(lfo_noise | (lfo_noise << 8));

    int32_t ampm = (int32_t)s_lfo_wave[y->regs[0x1B] & 3u][lfo];
    y->lfo_am = (uint8_t)(((ampm & 0xFF) * (int32_t)(y->regs[0x19] & 0x7Fu)) >> 7);
    return ((ampm >> 8) * (int32_t)(y->regs[0x1A] & 0x7Fu)) >> 7;
}

static void clock_fm(Ym2151 *y) {
    /* Timers A (10-bit) & B (8-bit, prescaled by 16 FM ticks) */
    uint8_t mode = y->regs[0x14];
    if (mode & 0x01u) {
        uint32_t ta = ((uint32_t)y->regs[0x10] << 2) | (y->regs[0x11] & 3u);
        y->timer_a_cnt++;
        if (y->timer_a_cnt >= (1024u - ta)) {
            y->timer_a_cnt = 0u;
            if (mode & 0x04u) y->status |= 0x01u;
            if (mode & 0x80u) trigger_csm(y);
        }
    }
    if (mode & 0x02u) {
        y->timer_b_sub++;
        if (y->timer_b_sub >= 16u) {
            y->timer_b_sub = 0u;
            y->timer_b_cnt++;
            if (y->timer_b_cnt >= (256u - (uint32_t)y->regs[0x12])) {
                y->timer_b_cnt = 0u;
                if (mode & 0x08u) y->status |= 0x02u;
            }
        }
    }

    int32_t lfo_raw_pm = clock_noise_and_lfo(y);

    /* EG clocks at FM_rate / 3 */
    int clock_eg = 0;
    y->eg_timer++;
    if (y->eg_timer >= 3u) {
        y->eg_timer = 0u;
        y->eg_counter++;
        if (y->eg_counter == 0u) y->eg_counter = 1u;
        clock_eg = 1;
    }

    int32_t sum_l = 0;
    int32_t sum_r = 0;
    int noise_en = (y->regs[0x0F] & 0x80u) != 0u;

    for (int ch = 0; ch < 8; ch++) {
        for (int s = 0; s < 4; s++) {
            Ym2151Op *op = &y->ch[ch].op[s];
            uint32_t pstep = op_phase_step(y, ch, s, lfo_raw_pm);
            op->phase = (op->phase + pstep) & 0xFFFFFu;

            if (!clock_eg) {
                continue;
            }
            uint8_t opoff = (uint8_t)(ch + s_op_reg_off[s]);
            uint32_t sl = (uint32_t)(y->regs[0xE0 + opoff] >> 4);
            sl |= (sl + 1u) & 0x10u;
            sl <<= 5;
            if (op->env_state == EG_ATTACK && op->env_att == 0u) {
                op->env_state = EG_DECAY;
            }
            if (op->env_state == EG_DECAY && op->env_att >= sl) {
                op->env_state = EG_SUSTAIN;
            }

            uint32_t rate = op_eg_rate(y, ch, s, op->env_state);
            uint32_t shift = rate >> 2;
            if (shift > 11u) shift = 11u;
            uint32_t rate_shift = 11u - shift;
            if (rate_shift == 0u || (y->eg_counter & ((1u << rate_shift) - 1u)) == 0u) {
                uint32_t idx = (y->eg_counter >> rate_shift) & 7u;
                uint32_t inc = (s_eg_inc[rate] >> (idx * 4u)) & 0x0Fu;
                if (op->env_state == EG_ATTACK) {
                    if (rate < 62u && inc != 0u) {
                        int32_t delta = ((~(int32_t)op->env_att) * (int32_t)inc) >> 4;
                        int32_t na = (int32_t)op->env_att + delta;
                        op->env_att = (na < 0) ? 0u : (uint16_t)na;
                    }
                } else {
                    uint32_t na = (uint32_t)op->env_att + inc;
                    op->env_att = (na > 0x3FFu) ? 0x3FFu : (uint16_t)na;
                }
            }
        }

        uint8_t pan_fb_alg = y->regs[0x20 + ch];
        if ((pan_fb_alg & 0xC0u) == 0u) {
            continue;
        }
        uint32_t am_off = lfo_am_offset(y, ch);
        uint32_t fb  = (pan_fb_alg >> 3) & 7u;
        uint32_t alg = pan_fb_alg & 7u;
        uint16_t aop = s_alg[alg];

        int32_t opmod = 0;
        if (fb != 0u) {
            opmod = ((int32_t)y->ch[ch].fb[0] + (int32_t)y->ch[ch].fb[1]) >> (10u - fb);
        }
        int32_t o1 = op_compute(y, ch, 0, (uint32_t)((int32_t)(y->ch[ch].op[0].phase >> 10) + opmod), am_off);
        y->ch[ch].fb[1] = y->ch[ch].fb[0];
        y->ch[ch].fb[0] = (int16_t)o1;

        int32_t opout[8];
        opout[0] = 0;
        opout[1] = o1;

        opmod = opout[aop & 1u] >> 1;
        opout[2] = op_compute(y, ch, 1, (uint32_t)((int32_t)(y->ch[ch].op[1].phase >> 10) + opmod), am_off);
        opout[5] = opout[1] + opout[2];

        opmod = opout[(aop >> 1) & 7u] >> 1;
        opout[3] = op_compute(y, ch, 2, (uint32_t)((int32_t)(y->ch[ch].op[2].phase >> 10) + opmod), am_off);
        opout[6] = opout[1] + opout[3];
        opout[7] = opout[2] + opout[3];

        int32_t res;
        if (noise_en && ch == 7) {
            res = op_compute_noise(y, ch, 3, am_off);
        } else {
            opmod = opout[(aop >> 4) & 7u] >> 1;
            res = op_compute(y, ch, 3, (uint32_t)((int32_t)(y->ch[ch].op[3].phase >> 10) + opmod), am_off);
        }
        if (aop & (1u << 7)) res += opout[1];
        if (aop & (1u << 8)) res += opout[2];
        if (aop & (1u << 9)) res += opout[3];

        if (pan_fb_alg & 0x40u) sum_l += res;
        if (pan_fb_alg & 0x80u) sum_r += res;
    }

    if (sum_l > 32767)  sum_l = 32767;
    if (sum_l < -32768) sum_l = -32768;
    if (sum_r > 32767)  sum_r = 32767;
    if (sum_r < -32768) sum_r = -32768;
    y->last_l = sum_l;
    y->last_r = sum_r;
}

float ym2151_render_sample(Ym2151 *y, double clock_hz, double out_rate) {
    /* OPM internal FM sample rate = clock / 64 (3.579545 MHz / 64 = 55,930.39 Hz) */
    double fm_rate = clock_hz / 64.0;
    int32_t acc_l = 0;
    int32_t acc_r = 0;
    int32_t ticks = 0;

    y->fm_accum += fm_rate / out_rate;
    while (y->fm_accum >= 1.0) {
        y->fm_accum -= 1.0;
        clock_fm(y);
        acc_l += y->last_l;
        acc_r += y->last_r;
        ticks++;
    }

    float l = (ticks > 0) ? ((float)acc_l / (float)ticks) : (float)y->last_l;
    float r = (ticks > 0) ? ((float)acc_r / (float)ticks) : (float)y->last_r;
    /* MAME ddragon.cpp:974-975 mixes L (0.35) + R (0.35) to mono */
    return (l + r) * 0.5f * (0.70f / 32768.0f);
}

void ym2151_render_stereo(Ym2151 *y, double clock_hz, double out_rate, float *out_l, float *out_r) {
    /* OPM internal FM sample rate = clock / 64 (3.579545 MHz / 64 = 55,930.39 Hz) */
    double fm_rate = clock_hz / 64.0;
    int32_t acc_l = 0;
    int32_t acc_r = 0;
    int32_t ticks = 0;

    y->fm_accum += fm_rate / out_rate;
    while (y->fm_accum >= 1.0) {
        y->fm_accum -= 1.0;
        clock_fm(y);
        acc_l += y->last_l;
        acc_r += y->last_r;
        ticks++;
    }

    float l = (ticks > 0) ? ((float)acc_l / (float)ticks) : (float)y->last_l;
    float r = (ticks > 0) ? ((float)acc_r / (float)ticks) : (float)y->last_r;
    /* MAME namcos1.cpp:1075-1076 stereo routing: L = 0.50, R = 0.50 */
    *out_l = l * (0.50f / 32768.0f);
    *out_r = r * (0.50f / 32768.0f);
}

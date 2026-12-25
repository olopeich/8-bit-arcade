#include "ym2203.h"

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

static uint16_t s_log_sin[256]; /* Quarter-wave log-sin table (4.8 fixed attenuation) */
static uint16_t s_exp_tbl[256]; /* 2^(-x/256) scaled to 0..8188 */
static int      s_tables_ready = 0;

/* Exact ymfm s_amplitudes[32] (biased so 0 == 0) */
static const int16_t s_ssg_amp[32] = {
        0,    32,    78,   141,   178,   222,   262,   306,
      369,   441,   509,   585,   701,   836,   965,  1112,
     1334,  1595,  1853,  2146,  2576,  3081,  3576,  4135,
     5000,  6006,  7023,  8155,  9963, 11976, 14132, 16382
};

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

/* OPN operator register offset for (channel 0..2, slot 0..3 = S1,S2,S3,S4)
 * Matches ymfm_opn.cpp:125-127: slot order = S1(+0), S2(+8), S3(+4), S4(+12).
 */
static const uint8_t s_op_reg_off[4] = { 0u, 8u, 4u, 12u };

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

void ym2203_init_tables(void) {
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
        int v = (int)(e * 2048.0 + 0.5); /* 11-bit mantissa -> << 2 in lookup */
        if (v > 2047) v = 2047;
        s_exp_tbl[i] = (uint16_t)v;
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

static inline uint16_t get_ch_block_freq(const Ym2203 *y, int ch, int slot) {
    /* Ch3 (ch==2) multi-frequency mode when reg 0x27 bits 7..6 != 0 */
    if (ch == 2 && (y->regs[0x27] & 0xC0u) != 0u) {
        if (slot == 0) return (uint16_t)(y->regs[0xA9] | ((uint16_t)(y->regs[0xAD] & 0x3Fu) << 8));
        if (slot == 1) return (uint16_t)(y->regs[0xAA] | ((uint16_t)(y->regs[0xAE] & 0x3Fu) << 8));
        if (slot == 2) return (uint16_t)(y->regs[0xA8] | ((uint16_t)(y->regs[0xAC] & 0x3Fu) << 8));
    }
    return (uint16_t)(y->regs[0xA0 + ch] | ((uint16_t)(y->regs[0xA4 + ch] & 0x3Fu) << 8));
}

static inline uint32_t opn_keycode(uint16_t bf) {
    uint32_t kc = (uint32_t)((bf >> 10) & 0x0Fu) << 1;
    uint32_t n = (uint32_t)((bf >> 7) & 0x0Fu);
    kc |= (0xFE80u >> n) & 1u;
    return kc;
}

static inline uint32_t op_phase_step(const Ym2203 *y, int ch, int slot) {
    uint8_t opoff = (uint8_t)(ch + s_op_reg_off[slot]);
    uint16_t bf = get_ch_block_freq(y, ch, slot);
    uint32_t kc = opn_keycode(bf);
    uint32_t dt = (y->regs[0x30 + opoff] >> 4) & 7u;
    int32_t dt_adj = (int32_t)s_detune[kc][dt & 3u];
    if (dt & 4u) {
        dt_adj = -dt_adj;
    }
    uint32_t fnum = (uint32_t)(bf & 0x7FFu) << 1;
    uint32_t block = (uint32_t)((bf >> 11) & 7u);
    int32_t pstep = (int32_t)((fnum << block) >> 2) + dt_adj;
    pstep &= 0x1FFFF;
    uint32_t mul = (uint32_t)(y->regs[0x30 + opoff] & 0x0Fu) * 2u;
    if (mul == 0u) {
        mul = 1u;
    }
    return ((uint32_t)pstep * mul) >> 1;
}

static inline uint32_t op_eg_rate(const Ym2203 *y, int ch, int slot, uint8_t env_state) {
    uint8_t opoff = (uint8_t)(ch + s_op_reg_off[slot]);
    uint16_t bf = get_ch_block_freq(y, ch, slot);
    uint32_t kc = opn_keycode(bf);
    uint32_t ks = (y->regs[0x50 + opoff] >> 6) & 3u;
    uint32_t ksrval = kc >> (ks ^ 3u);
    uint32_t raw;
    switch (env_state) {
        case EG_ATTACK:  raw = (uint32_t)(y->regs[0x50 + opoff] & 0x1Fu) * 2u; break;
        case EG_DECAY:   raw = (uint32_t)(y->regs[0x60 + opoff] & 0x1Fu) * 2u; break;
        case EG_SUSTAIN: raw = (uint32_t)(y->regs[0x70 + opoff] & 0x1Fu) * 2u; break;
        default:         raw = (uint32_t)(y->regs[0x80 + opoff] & 0x0Fu) * 4u + 2u; break;
    }
    return eff_rate(raw, ksrval);
}

static inline int32_t op_eval_wave(uint32_t phase_10bit, uint32_t att_10bit) {
    /* 10-bit sine index (0..1023) */
    uint32_t idx = phase_10bit & 0x3FFu;
    uint32_t sin_idx = (idx & 0xFFu);
    if (idx & 0x100u) {
        sin_idx ^= 0xFFu;
    }
    uint32_t total_att = (uint32_t)s_log_sin[sin_idx] + (att_10bit << 2);
    uint32_t shift = total_att >> 8;
    int32_t val;
    if (shift >= 13u) {
        val = 0;
    } else {
        uint32_t mant = s_exp_tbl[total_att & 0xFFu] << 2; /* 13-bit (0..8188) */
        val = (int32_t)(mant >> shift);
    }
    return (idx & 0x200u) ? -val : val;
}

static inline int32_t op_compute(const Ym2203 *y, int ch, int slot, uint32_t phase_10bit) {
    const Ym2203Op *op = &y->ch[ch].op[slot];
    if (op->env_att > 0x380u) {
        return 0; /* ymfm EG_QUIET = 0x380 */
    }
    uint8_t opoff = (uint8_t)(ch + s_op_reg_off[slot]);
    uint32_t env = op->env_att;
    uint8_t ssg_eg = y->regs[0x90 + opoff] & 0x0Fu;
    if ((ssg_eg & 0x08u) && op->ssg_inv) {
        env = (0x200u - env) & 0x3FFu;
    }
    uint32_t tl = (uint32_t)(y->regs[0x40 + opoff] & 0x7Fu) << 3;
    uint32_t att = env + tl;
    if (att > 0x3FFu) {
        att = 0x3FFu;
    }
    return op_eval_wave(phase_10bit, att);
}

static void op_keyon(Ym2203 *y, int ch, int slot, uint8_t on) {
    Ym2203Op *op = &y->ch[ch].op[slot];
    if (op->key_state == on) {
        return;
    }
    op->key_state = on;
    if (on) {
        op->phase = 0u;
        op->env_state = EG_ATTACK;
        uint8_t opoff = (uint8_t)(ch + s_op_reg_off[slot]);
        uint8_t ssg_eg = y->regs[0x90 + opoff] & 0x0Fu;
        op->ssg_inv = (uint8_t)(((ssg_eg & 0x08u) && (ssg_eg & 0x04u)) ? 1u : 0u);
        uint32_t ar = op_eg_rate(y, ch, slot, EG_ATTACK);
        if (ar >= 62u) {
            op->env_att = 0u;
        }
        y->key_ons++;
    } else {
        uint8_t opoff = (uint8_t)(ch + s_op_reg_off[slot]);
        uint8_t ssg_eg = y->regs[0x90 + opoff] & 0x0Fu;
        if ((ssg_eg & 0x08u) && op->ssg_inv) {
            op->env_att = (uint16_t)((0x200u - op->env_att) & 0x3FFu);
            op->ssg_inv = 0u;
        }
        op->env_state = EG_RELEASE;
    }
}

void ym2203_reset(Ym2203 *y) {
    ym2203_init_tables();
    memset(y, 0, sizeof(*y));
    y->prescale = 6u;
    y->ssg_noise_lfsr = 1u;
    for (int ch = 0; ch < 3; ch++) {
        for (int s = 0; s < 4; s++) {
            y->ch[ch].op[s].env_att = 0x3FFu;
            y->ch[ch].op[s].env_state = EG_RELEASE;
        }
    }
}

uint8_t ym2203_read(const Ym2203 *y, uint8_t offset) {
    if ((offset & 1u) == 0u) {
        return y->status;
    }
    if (y->addr < 0x10u) {
        return y->regs[y->addr];
    }
    return 0x00u;
}

void ym2203_write(Ym2203 *y, uint8_t offset, uint8_t data) {
    if ((offset & 1u) == 0u) {
        y->addr = data;
        if (data == 0x2Du) {
            y->prescale = 6u;
        } else if (data == 0x2Eu && y->prescale == 6u) {
            y->prescale = 3u;
        } else if (data == 0x2Fu) {
            y->prescale = 2u;
        }
        return;
    }
    uint8_t reg = y->addr;
    y->reg_writes++;

    if (reg == 0x0Du) {
        /* Writing SSG envelope shape resets envelope phase */
        y->regs[reg] = (uint8_t)(data & 0x0Fu);
        y->ssg_env_cnt = 0u;
        y->ssg_env_state = 0u;
        return;
    }

    if ((reg & 0xF0u) == 0xA0u) {
        if ((reg & 3u) == 3u) {
            return;
        }
        uint8_t latch_reg = (uint8_t)(0xB8u | ((reg >> 3) & 1u));
        if (reg & 4u) {
            y->regs[latch_reg] = (uint8_t)(data & 0x3Fu);
        } else {
            y->regs[reg] = data;
            y->regs[reg | 4u] = y->regs[latch_reg];
        }
        return;
    }

    if ((reg & 0xF8u) == 0xB8u) {
        return;
    }

    uint8_t prev = y->regs[reg];
    y->regs[reg] = data;

    if (reg == 0x27u) {
        if ((data & 0x01u) && !(prev & 0x01u)) {
            y->timer_a_cnt = 0u;
        }
        if ((data & 0x02u) && !(prev & 0x02u)) {
            y->timer_b_cnt = 0u;
            y->timer_b_sub = 0u;
        }
        if (data & 0x10u) y->status &= (uint8_t)~0x01u;
        if (data & 0x20u) y->status &= (uint8_t)~0x02u;
        return;
    }

    if (reg == 0x28u) {
        int ch = data & 3;
        if (ch < 3) {
            op_keyon(y, ch, 0, (uint8_t)((data >> 4) & 1u));
            op_keyon(y, ch, 1, (uint8_t)((data >> 5) & 1u));
            op_keyon(y, ch, 2, (uint8_t)((data >> 6) & 1u));
            op_keyon(y, ch, 3, (uint8_t)((data >> 7) & 1u));
        }
        return;
    }
}

static void clock_fm(Ym2203 *y) {
    /* Timers A & B */
    uint8_t mode = y->regs[0x27];
    if (mode & 0x01u) {
        uint32_t ta = ((uint32_t)y->regs[0x24] << 2) | (y->regs[0x25] & 3u);
        y->timer_a_cnt++;
        if (y->timer_a_cnt >= (1024u - ta)) {
            y->timer_a_cnt = 0u;
            if (mode & 0x04u) y->status |= 0x01u;
        }
    }
    if (mode & 0x02u) {
        y->timer_b_sub++;
        if (y->timer_b_sub >= 16u) {
            y->timer_b_sub = 0u;
            y->timer_b_cnt++;
            if (y->timer_b_cnt >= (256u - (uint32_t)y->regs[0x26])) {
                y->timer_b_cnt = 0u;
                if (mode & 0x08u) y->status |= 0x02u;
            }
        }
    }

    /* EG clocks at FM_rate / 3 */
    int clock_eg = 0;
    y->eg_timer++;
    if (y->eg_timer >= 3u) {
        y->eg_timer = 0u;
        y->eg_counter++;
        if (y->eg_counter == 0u) y->eg_counter = 1u;
        clock_eg = 1;
    }

    int32_t sum = 0;
    for (int ch = 0; ch < 3; ch++) {
        /* 1. Advance phase & EG for all 4 operators */
        for (int s = 0; s < 4; s++) {
            Ym2203Op *op = &y->ch[ch].op[s];
            uint32_t pstep = op_phase_step(y, ch, s);
            op->phase = (op->phase + pstep) & 0xFFFFFu;

            if (!clock_eg) {
                continue;
            }
            uint8_t opoff = (uint8_t)(ch + s_op_reg_off[s]);
            uint8_t ssg_eg = y->regs[0x90 + opoff] & 0x0Fu;

            /* SSG-EG transition when attenuation crosses 0x200 */
            if ((ssg_eg & 0x08u) == 0u) {
                op->ssg_inv = 0u;
            } else if (op->env_att >= 0x200u) {
                if (ssg_eg & 0x01u) {
                    op->ssg_inv = (uint8_t)(((ssg_eg >> 2) ^ (ssg_eg >> 1)) & 1u);
                    if (op->env_state != EG_ATTACK) {
                        op->env_att = op->ssg_inv ? 0x200u : 0x3FFu;
                    }
                } else {
                    if (ssg_eg & 0x02u) op->ssg_inv ^= 1u;
                    else op->phase = 0u;
                    if (op->env_state == EG_DECAY || op->env_state == EG_SUSTAIN) {
                        op->env_state = EG_ATTACK;
                        uint32_t ar = op_eg_rate(y, ch, s, EG_ATTACK);
                        if (ar >= 62u) op->env_att = 0u;
                    }
                }
                if (op->env_state == EG_RELEASE) {
                    op->env_att = 0x3FFu;
                }
            }

            /* State transitions */
            uint32_t sl = (uint32_t)(y->regs[0x80 + opoff] >> 4);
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
                    if (ssg_eg & 0x08u) {
                        if (op->env_att < 0x200u) {
                            inc <<= 2;
                        }
                    }
                    uint32_t na = (uint32_t)op->env_att + inc;
                    op->env_att = (na > 0x3FFu) ? 0x3FFu : (uint16_t)na;
                }
            }
        }

        /* 2. Combine 4 operators via exact ymfm algorithm table */
        uint8_t fb_alg = y->regs[0xB0 + ch];
        uint32_t fb  = (fb_alg >> 3) & 7u;
        uint32_t alg = fb_alg & 7u;
        uint16_t aop = s_alg[alg];

        int32_t opmod = 0;
        if (fb != 0u) {
            opmod = ((int32_t)y->ch[ch].fb[0] + (int32_t)y->ch[ch].fb[1]) >> (10u - fb);
        }
        int32_t o1 = op_compute(y, ch, 0, (uint32_t)((int32_t)(y->ch[ch].op[0].phase >> 10) + opmod));
        y->ch[ch].fb[1] = y->ch[ch].fb[0];
        y->ch[ch].fb[0] = (int16_t)o1;

        int32_t opout[8];
        opout[0] = 0;
        opout[1] = o1;

        opmod = opout[aop & 1u] >> 1;
        opout[2] = op_compute(y, ch, 1, (uint32_t)((int32_t)(y->ch[ch].op[1].phase >> 10) + opmod));
        opout[5] = opout[1] + opout[2];

        opmod = opout[(aop >> 1) & 7u] >> 1;
        opout[3] = op_compute(y, ch, 2, (uint32_t)((int32_t)(y->ch[ch].op[2].phase >> 10) + opmod));
        opout[6] = opout[1] + opout[3];
        opout[7] = opout[2] + opout[3];

        opmod = opout[(aop >> 4) & 7u] >> 1;
        int32_t res = op_compute(y, ch, 3, (uint32_t)((int32_t)(y->ch[ch].op[3].phase >> 10) + opmod));
        if (aop & (1u << 7)) res += opout[1];
        if (aop & (1u << 8)) res += opout[2];
        if (aop & (1u << 9)) res += opout[3];
        sum += res;
    }

    if (sum > 32767) sum = 32767;
    if (sum < -32768) sum = -32768;
    y->last_fm = sum;
}

static void clock_ssg(Ym2203 *y) {
    for (int ch = 0; ch < 3; ch++) {
        uint16_t period = (uint16_t)(y->regs[ch * 2] | ((uint16_t)(y->regs[ch * 2 + 1] & 0x0Fu) << 8));
        y->ssg_tone_cnt[ch]++;
        if (y->ssg_tone_cnt[ch] >= period) {
            y->ssg_tone_state[ch] ^= 1u;
            y->ssg_tone_cnt[ch] = 0u;
        }
    }

    uint16_t nper = (uint16_t)(y->regs[0x06] & 0x1Fu);
    y->ssg_noise_cnt++;
    if ((y->ssg_noise_cnt >> 1) >= nper && y->ssg_noise_cnt != 1u) {
        y->ssg_noise_lfsr ^= (((y->ssg_noise_lfsr & 1u) ^ ((y->ssg_noise_lfsr >> 3) & 1u)) << 17);
        y->ssg_noise_lfsr >>= 1;
        y->ssg_noise_cnt = 0u;
    }

    uint16_t eper = (uint16_t)(y->regs[0x0B] | ((uint16_t)y->regs[0x0C] << 8));
    y->ssg_env_cnt++;
    if (y->ssg_env_cnt >= eper) {
        y->ssg_env_cnt = 0u;
        if (y->ssg_env_state < 64u) {
            y->ssg_env_state++;
        } else {
            y->ssg_env_state = 32u;
        }
    }

    uint8_t shape = y->regs[0x0D] & 0x0Fu;
    uint32_t env_hold = (shape & 1u);
    uint32_t env_alt  = (shape >> 1) & 1u;
    uint32_t env_att  = (shape >> 2) & 1u;
    uint32_t env_cont = (shape >> 3) & 1u;
    uint32_t env_vol;
    if ((env_hold || !env_cont) && y->ssg_env_state >= 32u) {
        y->ssg_env_state = 32u;
        env_vol = ((env_att ^ env_alt) && env_cont) ? 31u : 0u;
    } else {
        uint32_t atk = env_att ^ (env_alt ? ((y->ssg_env_state >> 5) & 1u) : 0u);
        env_vol = (y->ssg_env_state & 31u) ^ (atk ? 0u : 31u);
    }

    uint8_t mixer = y->regs[0x07];
    for (int ch = 0; ch < 3; ch++) {
        uint32_t tone_on  = ((mixer >> ch) & 1u) | y->ssg_tone_state[ch];
        uint32_t noise_on = ((mixer >> (ch + 3)) & 1u) | (y->ssg_noise_lfsr & 1u);
        uint32_t vol;
        if (!(tone_on & noise_on)) {
            vol = 0u;
        } else if (y->regs[0x08 + ch] & 0x10u) {
            vol = env_vol;
        } else {
            vol = (uint32_t)(y->regs[0x08 + ch] & 0x0Fu) * 2u;
            if (vol != 0u) vol |= 1u;
        }
        y->last_ssg[ch] = s_ssg_amp[vol];
    }
}

float ym2203_render_sample(Ym2203 *y, double clock_hz, double out_rate) {
    /* Exact ymfm_opn.cpp:900-938 clock ratios:
     *   FM rate  = clock / (12 * prescale)
     *   SSG rate = clock / (8 * (prescale / 3)) -> clock/16 @6, clock/8 @3, clock/4 @2
     */
    double prescale = (double)(y->prescale ? y->prescale : 6u);
    double fm_rate  = clock_hz / (12.0 * prescale);
    double ssg_div  = (y->prescale == 2u) ? 4.0 : ((y->prescale == 3u) ? 8.0 : 16.0);
    double ssg_rate = clock_hz / ssg_div;

    y->fm_accum += fm_rate / out_rate;
    while (y->fm_accum >= 1.0) {
        y->fm_accum -= 1.0;
        clock_fm(y);
    }

    int32_t ssg_sum_acc = 0;
    int32_t ssg_ticks = 0;
    y->ssg_accum += ssg_rate / out_rate;
    while (y->ssg_accum >= 1.0) {
        y->ssg_accum -= 1.0;
        clock_ssg(y);
        ssg_sum_acc += (int32_t)y->last_ssg[0] + (int32_t)y->last_ssg[1] + (int32_t)y->last_ssg[2];
        ssg_ticks++;
    }

    float ssg_avg = (ssg_ticks > 0)
        ? ((float)ssg_sum_acc / (float)ssg_ticks)
        : (float)(y->last_ssg[0] + y->last_ssg[1] + y->last_ssg[2]);

    /* Exact MAME gng.cpp:608-617 & ymfm_mame.h:275 routes:
     *   SSG ch0/ch1/ch2 = 0.40 each (/32768), FM = 0.20 (/32768)
     */
    float ssg_out = ssg_avg * (0.40f / 32768.0f);
    float fm_out  = (float)y->last_fm * (0.20f / 32768.0f);
    return ssg_out + fm_out;
}

void ym2203_render_channels(Ym2203 *y, double clock_hz, double out_rate, float *out_fm, float out_ssg[3]) {
    double prescale = (double)(y->prescale ? y->prescale : 6u);
    double fm_rate  = clock_hz / (12.0 * prescale);
    double ssg_div  = (y->prescale == 2u) ? 4.0 : ((y->prescale == 3u) ? 8.0 : 16.0);
    double ssg_rate = clock_hz / ssg_div;

    y->fm_accum += fm_rate / out_rate;
    while (y->fm_accum >= 1.0) {
        y->fm_accum -= 1.0;
        clock_fm(y);
    }

    int32_t ssg_sum[3] = { 0, 0, 0 };
    int32_t ssg_ticks = 0;
    y->ssg_accum += ssg_rate / out_rate;
    while (y->ssg_accum >= 1.0) {
        y->ssg_accum -= 1.0;
        clock_ssg(y);
        ssg_sum[0] += (int32_t)y->last_ssg[0];
        ssg_sum[1] += (int32_t)y->last_ssg[1];
        ssg_sum[2] += (int32_t)y->last_ssg[2];
        ssg_ticks++;
    }

    for (int i = 0; i < 3; i++) {
        float avg = (ssg_ticks > 0) ? ((float)ssg_sum[i] / (float)ssg_ticks) : (float)y->last_ssg[i];
        out_ssg[i] = avg / 32768.0f;
    }
    *out_fm = (float)y->last_fm / 32768.0f;
}

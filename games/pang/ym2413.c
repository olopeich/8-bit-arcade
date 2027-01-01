#include "ym2413.h"

#include <math.h>
#include <string.h>

/* Clean-room Yamaha YM2413 (OPLL) implementation (BSD-3-Clause).
 * Reference specification: YM2413 Application Manual & standard OPLL behavior.
 */

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

enum {
    EG_IDLE    = 0,
    EG_ATTACK  = 1,
    EG_DECAY   = 2,
    EG_SUSTAIN = 3,
    EG_RELEASE = 4,
    EG_DAMP    = 5
};

/* Standard 15 built-in Yamaha YM2413 ROM instruments + 3 rhythm patches.
 * Byte layout per patch:
 *   0: mod AM(7) PM(6) EG(5) KSR(4) MULT(3..0)
 *   1: car AM(7) PM(6) EG(5) KSR(4) MULT(3..0)
 *   2: mod KSL(7..6) TL(5..0)
 *   3: car KSL(7..6) DC(4) DM(3) FB(2..0)
 *   4: mod AR(7..4) DR(3..0)
 *   5: car AR(7..4) DR(3..0)
 *   6: mod SL(7..4) RR(3..0)
 *   7: car SL(7..4) RR(3..0)
 */
static const uint8_t s_opll_patches[19][8] = {
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, /* 0: User (uses regs 0x00..0x07) */
    { 0x71, 0x61, 0x1E, 0x17, 0xD0, 0x78, 0x00, 0x17 }, /* 1: Violin */
    { 0x13, 0x41, 0x1A, 0x0D, 0xD8, 0xF7, 0x23, 0x13 }, /* 2: Guitar */
    { 0x13, 0x01, 0x99, 0x00, 0xF2, 0xC4, 0x21, 0x23 }, /* 3: Piano */
    { 0x11, 0x61, 0x0E, 0x07, 0x8D, 0x64, 0x70, 0x27 }, /* 4: Flute */
    { 0x32, 0x21, 0x1E, 0x06, 0xE1, 0x76, 0x01, 0x28 }, /* 5: Clarinet */
    { 0x31, 0x22, 0x16, 0x05, 0xE0, 0x71, 0x00, 0x18 }, /* 6: Oboe */
    { 0x21, 0x61, 0x1D, 0x07, 0x82, 0x81, 0x11, 0x07 }, /* 7: Trumpet */
    { 0x33, 0x21, 0x2D, 0x13, 0xB0, 0x70, 0x00, 0x07 }, /* 8: Organ */
    { 0x61, 0x61, 0x1B, 0x06, 0x64, 0x65, 0x10, 0x17 }, /* 9: Horn */
    { 0x41, 0x61, 0x0B, 0x18, 0x85, 0xF0, 0x81, 0x07 }, /* 10: Synthesizer */
    { 0x33, 0x01, 0x83, 0x11, 0xEA, 0xEF, 0x10, 0x04 }, /* 11: Harpsichord */
    { 0x17, 0xC1, 0x24, 0x07, 0xF8, 0xF8, 0x22, 0x12 }, /* 12: Vibraphone */
    { 0x61, 0x50, 0x0C, 0x05, 0xD2, 0xF5, 0x40, 0x42 }, /* 13: Synth Bass */
    { 0x01, 0x01, 0x55, 0x03, 0xE9, 0x90, 0x03, 0x02 }, /* 14: Acoustic Bass */
    { 0x41, 0x41, 0x89, 0x03, 0xF1, 0xE4, 0xC0, 0x13 }, /* 15: Electric Guitar */
    { 0x01, 0x01, 0x18, 0x0F, 0xDF, 0xF8, 0x6A, 0x6D }, /* 16: BD (ch 6) */
    { 0x01, 0x01, 0x00, 0x00, 0xC8, 0xD8, 0xA7, 0x68 }, /* 17: HH/SD (ch 7) */
    { 0x05, 0x01, 0x00, 0x00, 0xF8, 0xAA, 0x59, 0x55 }, /* 18: TOM/TC (ch 8) */
};

/* Multiplier table in x2 units (divide by 2 after multiplying) */
static const uint32_t s_mult_table[16] = {
    1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30
};

/* Key scale level base table (0.375 dB units) indexed by F-num[8:5] */
static const uint8_t s_ksl_rom[16] = {
    0, 24, 32, 37, 40, 43, 45, 47, 48, 50, 51, 52, 53, 54, 55, 56
};

/* Rate increment table (OPL/OPLL 8-step cycle) */
static const uint8_t s_eg_inc[15][8] = {
    { 0,1,0,1,0,1,0,1 }, /* 0 */
    { 0,1,0,1,1,1,0,1 }, /* 1 */
    { 0,1,1,1,0,1,1,1 }, /* 2 */
    { 0,1,1,1,1,1,1,1 }, /* 3 */
    { 1,1,1,1,1,1,1,1 }, /* 4 */
    { 1,1,1,2,1,1,1,2 }, /* 5 */
    { 1,2,1,2,1,2,1,2 }, /* 6 */
    { 1,2,2,2,1,2,2,2 }, /* 7 */
    { 2,2,2,2,2,2,2,2 }, /* 8 */
    { 2,2,2,4,2,2,2,4 }, /* 9 */
    { 2,4,2,4,2,4,2,4 }, /* 10 */
    { 2,4,4,4,2,4,4,4 }, /* 11 */
    { 4,4,4,4,4,4,4,4 }, /* 12 */
    { 4,4,4,8,4,4,4,8 }, /* 13 */
    { 8,8,8,8,8,8,8,8 }, /* 14 */
};

/* Vibrato depth table in 1/8 fnum units (PM ~ 6.4 Hz, +/- 13.7 cents) */
static const int8_t s_pm_table[8] = { 0, 1, 2, 1, 0, -1, -2, -1 };

/* Full-sine and half-sine LUTs (10-bit phase, signed -2047..2047 linear) */
static int32_t s_full_sin[1024];
static int32_t s_half_sin[1024];
/* Exponential attenuation table: 0 (0 dB) .. 255 (96 dB), maps to 0.0..1.0 scale * 4096 */
static int32_t s_atten_lut[256];
static int     s_tables_ready = 0;

void ym2413_init_tables(void) {
    if (s_tables_ready) {
        return;
    }
    for (int i = 0; i < 1024; i++) {
        double s = sin((2.0 * M_PI * (double)i) / 1024.0);
        int32_t v = (int32_t)lrint(s * 2047.0);
        s_full_sin[i] = v;
        s_half_sin[i] = (i < 512) ? v : 0;
    }
    for (int i = 0; i < 256; i++) {
        if (i >= 127) {
            s_atten_lut[i] = 0;
        } else {
            double db = (double)i * 0.375;
            double lin = pow(10.0, -db / 20.0);
            s_atten_lut[i] = (int32_t)lrint(lin * 4096.0);
        }
    }
    s_tables_ready = 1;
}

static inline const uint8_t *get_patch(const Ym2413 *ym, int ch) {
    if (ym->rhythm_mode && ch >= 6) {
        return s_opll_patches[16 + (ch - 6)];
    }
    uint8_t inst = (uint8_t)((ym->regs[0x30 + ch] >> 4) & 0x0Fu);
    if (inst == 0u) {
        return &ym->regs[0x00];
    }
    return s_opll_patches[inst];
}

static inline uint32_t ch_fnum(const Ym2413 *ym, int ch) {
    return (uint32_t)ym->regs[0x10 + ch] | (((uint32_t)(ym->regs[0x20 + ch] & 0x01u)) << 8);
}

static inline uint32_t ch_block(const Ym2413 *ym, int ch) {
    return (uint32_t)((ym->regs[0x20 + ch] >> 1) & 0x07u);
}

static uint32_t calc_ksl_tl(const Ym2413 *ym, int ch, int is_car, uint32_t fnum, uint32_t block) {
    const uint8_t *p = get_patch(ym, ch);
    uint8_t ksl_bits = (uint8_t)(((is_car ? p[3] : p[2]) >> 6) & 0x03u);
    uint32_t ksl = 0u;
    if (ksl_bits != 0u) {
        int32_t val = (int32_t)s_ksl_rom[(fnum >> 5) & 0x0Fu] - (int32_t)((7u - block) * 8u);
        if (val > 0) {
            static const uint8_t shift[4] = { 8, 2, 1, 0 };
            ksl = (uint32_t)(val >> shift[ksl_bits]);
        }
    }
    if (is_car) {
        uint32_t vol = (uint32_t)(ym->regs[0x30 + ch] & 0x0Fu);
        return ksl + vol * 8u; /* 3.0 dB/step -> 8 * 0.375 dB */
    }
    if (ym->rhythm_mode && ch == 7) {
        /* HH volume is upper nibble of reg 0x37 */
        uint32_t hh_vol = (uint32_t)((ym->regs[0x37] >> 4) & 0x0Fu);
        return ksl + hh_vol * 8u;
    }
    if (ym->rhythm_mode && ch == 8) {
        /* TOM volume is upper nibble of reg 0x38 */
        uint32_t tom_vol = (uint32_t)((ym->regs[0x38] >> 4) & 0x0Fu);
        return ksl + tom_vol * 8u;
    }
    uint32_t tl = (uint32_t)(p[2] & 0x3Fu);
    return ksl + tl * 2u; /* 0.75 dB/step -> 2 * 0.375 dB */
}

static uint32_t calc_pg_step(uint32_t fnum, uint32_t block, uint8_t mult_idx, int pm_en, uint32_t pm_phase) {
    uint32_t f = fnum;
    if (pm_en) {
        int32_t delta = (int32_t)((fnum >> 6) & 0x07u) * s_pm_table[(pm_phase >> 10) & 7u];
        int32_t adj = (int32_t)f + (delta >> 1);
        if (adj < 0) adj = 0;
        f = (uint32_t)adj;
    }
    uint32_t inc = (f << block);
    return (inc * s_mult_table[mult_idx & 0x0Fu]) >> 1;
}

static void slot_key_on(Ym2413Slot *s) {
    if (!s->key_on) {
        s->key_on = 1u;
        if (s->eg_state == EG_IDLE || s->eg_out >= 120u) {
            s->phase    = 0u;
            s->eg_state = EG_ATTACK;
        } else {
            s->eg_state = EG_DAMP;
        }
    }
}

static void slot_key_off(Ym2413Slot *s) {
    if (s->key_on) {
        s->key_on = 0u;
        if (s->eg_state != EG_IDLE) {
            s->eg_state = EG_RELEASE;
        }
    }
}

static void update_rhythm_keys(Ym2413 *ym, uint8_t r) {
    uint8_t mode = (r & 0x20u) ? 1u : 0u;
    if (mode != ym->rhythm_mode) {
        ym->rhythm_mode = mode;
        if (!mode) {
            /* Return channels 6..8 to normal key-on state */
            for (int ch = 6; ch < 9; ch++) {
                uint8_t kon = (ym->regs[0x20 + ch] & 0x10u) ? 1u : 0u;
                if (kon) {
                    slot_key_on(&ym->slots[ch * 2]);
                    slot_key_on(&ym->slots[ch * 2 + 1]);
                } else {
                    slot_key_off(&ym->slots[ch * 2]);
                    slot_key_off(&ym->slots[ch * 2 + 1]);
                }
            }
        }
    }
    if (ym->rhythm_mode) {
        /* BD (ch 6 mod+car) */
        if (r & 0x10u) { slot_key_on(&ym->slots[12]); slot_key_on(&ym->slots[13]); }
        else           { slot_key_off(&ym->slots[12]); slot_key_off(&ym->slots[13]); }
        /* SD (ch 7 car) */
        if (r & 0x08u) { slot_key_on(&ym->slots[15]); }
        else           { slot_key_off(&ym->slots[15]); }
        /* TOM (ch 8 mod) */
        if (r & 0x04u) { slot_key_on(&ym->slots[16]); }
        else           { slot_key_off(&ym->slots[16]); }
        /* TC (ch 8 car) */
        if (r & 0x02u) { slot_key_on(&ym->slots[17]); }
        else           { slot_key_off(&ym->slots[17]); }
        /* HH (ch 7 mod) */
        if (r & 0x01u) { slot_key_on(&ym->slots[14]); }
        else           { slot_key_off(&ym->slots[14]); }
    }
    ym->rhythm_prev = r;
}

void ym2413_reset(Ym2413 *ym) {
    ym2413_init_tables();
    memset(ym, 0, sizeof(*ym));
    ym->noise_lfsr = 1u;
    for (int i = 0; i < YM2413_SLOTS; i++) {
        ym->slots[i].eg_state = EG_IDLE;
        ym->slots[i].eg_out   = 127u;
    }
}

void ym2413_write_addr(Ym2413 *ym, uint8_t addr) {
    ym->addr_latch = (uint8_t)(addr & 0x3Fu);
}

void ym2413_write_data(Ym2413 *ym, uint8_t data) {
    uint8_t reg = ym->addr_latch;
    if (reg >= 0x40u) {
        return;
    }
    ym->regs[reg] = data;
    ym->reg_writes++;

    if (reg == 0x0Eu) {
        update_rhythm_keys(ym, data);
    } else if (reg >= 0x20u && reg <= 0x28u) {
        int ch = (int)(reg - 0x20u);
        if (!ym->rhythm_mode || ch < 6) {
            if (data & 0x10u) {
                slot_key_on(&ym->slots[ch * 2]);
                slot_key_on(&ym->slots[ch * 2 + 1]);
            } else {
                slot_key_off(&ym->slots[ch * 2]);
                slot_key_off(&ym->slots[ch * 2 + 1]);
            }
        }
    }
}

static uint32_t eg_effective_rate(uint32_t raw_rate, uint32_t ksr_val) {
    if (raw_rate == 0u) {
        return 0u;
    }
    uint32_t r = raw_rate * 4u + ksr_val;
    return (r > 63u) ? 63u : r;
}

static void step_eg_slot(Ym2413 *ym, Ym2413Slot *s, int ch, int is_car) {
    if (s->eg_state == EG_IDLE) {
        s->eg_out = 127u;
        return;
    }
    const uint8_t *p = get_patch(ym, ch);
    uint8_t op0  = is_car ? p[1] : p[0];
    uint8_t op4  = is_car ? p[5] : p[4];
    uint8_t op6  = is_car ? p[7] : p[6];
    uint8_t ksr  = (op0 & 0x10u) ? 1u : 0u;
    uint8_t eg_t = (op0 & 0x20u) ? 1u : 0u;
    uint8_t sust = (ym->regs[0x20 + ch] & 0x20u) ? 1u : 0u;

    uint32_t fnum  = ch_fnum(ym, ch);
    uint32_t block = ch_block(ym, ch);
    uint32_t ksr_v = ksr ? ((block << 1) | ((fnum >> 8) & 1u)) : (block >> 1);

    uint32_t ar = (uint32_t)((op4 >> 4) & 0x0Fu);
    uint32_t dr = (uint32_t)(op4 & 0x0Fu);
    uint32_t sl = (uint32_t)((op6 >> 4) & 0x0Fu) * 8u; /* 0..120 */
    uint32_t rr = (uint32_t)(op6 & 0x0Fu);

    uint32_t rate = 0u;
    switch (s->eg_state) {
        case EG_DAMP:
            rate = eg_effective_rate(12u, ksr_v);
            break;
        case EG_ATTACK:
            rate = eg_effective_rate(ar, ksr_v);
            break;
        case EG_DECAY:
            rate = eg_effective_rate(dr, ksr_v);
            break;
        case EG_SUSTAIN:
            rate = eg_t ? 0u : eg_effective_rate(rr, ksr_v);
            break;
        case EG_RELEASE:
            if (ym->rhythm_mode && ch >= 6) {
                rate = eg_effective_rate(rr, ksr_v);
            } else if (sust) {
                rate = eg_effective_rate(5u, ksr_v);
            } else if (eg_t) {
                rate = eg_effective_rate(7u, ksr_v);
            } else {
                rate = eg_effective_rate(rr, ksr_v);
            }
            break;
        default:
            break;
    }

    if (rate == 0u) {
        return;
    }

    uint32_t hi = rate >> 2;
    uint32_t lo = rate & 3u;
    if (s->eg_state == EG_ATTACK && hi >= 15u) {
        s->eg_out   = 0u;
        s->eg_state = EG_DECAY;
        return;
    }

    int32_t shift = 13 - (int32_t)hi;
    if (shift < 0) shift = 0;
    uint32_t mask = (1u << shift) - 1u;
    if ((ym->eg_counter & mask) != 0u) {
        return;
    }

    uint32_t row = (hi < 12u) ? lo : (4u * (hi - 12u) + lo);
    if (row > 14u) row = 14u;
    uint32_t inc = s_eg_inc[row][(ym->eg_counter >> shift) & 7u];
    if (inc == 0u) {
        return;
    }

    if (s->eg_state == EG_ATTACK) {
        int32_t cur = (int32_t)s->eg_out;
        int32_t step = (int32_t)(((~(uint32_t)cur & 0x7Fu) * inc) >> 4);
        if (step == 0) step = 1;
        cur -= step;
        if (cur <= 0) {
            s->eg_out   = 0u;
            s->eg_state = EG_DECAY;
        } else {
            s->eg_out = (uint8_t)cur;
        }
    } else if (s->eg_state == EG_DAMP) {
        int32_t cur = (int32_t)s->eg_out + (int32_t)inc;
        if (cur >= 127) {
            s->eg_out   = 127u;
            s->phase    = 0u;
            s->eg_state = EG_ATTACK;
        } else {
            s->eg_out = (uint8_t)cur;
        }
    } else {
        int32_t cur = (int32_t)s->eg_out + (int32_t)inc;
        if (cur >= 127) {
            s->eg_out   = 127u;
            s->eg_state = EG_IDLE;
        } else {
            s->eg_out = (uint8_t)cur;
            if (s->eg_state == EG_DECAY && s->eg_out >= sl) {
                s->eg_state = EG_SUSTAIN;
            }
        }
    }
}

static inline int32_t op_eval(uint32_t phase10, uint32_t atten, int half_wave) {
    if (atten >= 127u) {
        return 0;
    }
    int32_t w = half_wave ? s_half_sin[phase10 & 1023u] : s_full_sin[phase10 & 1023u];
    return (w * s_atten_lut[atten]) >> 12;
}

static inline uint32_t am_value(uint32_t am_phase) {
    /* Triangle tremolo ~3.7 Hz, 0..12 (4.5 dB in 0.375 dB steps) */
    uint32_t t = (am_phase >> 9) & 31u;
    if (t >= 16u) t = 31u - t;
    return (t * 3u) >> 2;
}

static int32_t render_melody_ch(Ym2413 *ym, int ch, uint32_t am_val) {
    Ym2413Slot *mod = &ym->slots[ch * 2];
    Ym2413Slot *car = &ym->slots[ch * 2 + 1];
    if (car->eg_state == EG_IDLE && mod->eg_state == EG_IDLE) {
        return 0;
    }
    const uint8_t *p = get_patch(ym, ch);
    uint32_t fnum  = ch_fnum(ym, ch);
    uint32_t block = ch_block(ym, ch);

    uint8_t m_am = (p[0] & 0x80u) ? 1u : 0u;
    uint8_t m_pm = (p[0] & 0x40u) ? 1u : 0u;
    uint8_t c_am = (p[1] & 0x80u) ? 1u : 0u;
    uint8_t c_pm = (p[1] & 0x40u) ? 1u : 0u;
    int     dm   = (p[3] & 0x08u) ? 1 : 0;
    int     dc   = (p[3] & 0x10u) ? 1 : 0;
    uint8_t fb   = (uint8_t)(p[3] & 0x07u);

    mod->phase += calc_pg_step(fnum, block, (uint8_t)(p[0] & 0x0Fu), m_pm, ym->pm_phase);
    car->phase += calc_pg_step(fnum, block, (uint8_t)(p[1] & 0x0Fu), c_pm, ym->pm_phase);

    step_eg_slot(ym, mod, ch, 0);
    step_eg_slot(ym, car, ch, 1);

    /* Modulator with self-feedback */
    int32_t fb_in = fb ? ((mod->feedback[0] + mod->feedback[1]) >> (9 - fb)) : 0;
    uint32_t m_att = (uint32_t)mod->eg_out + calc_ksl_tl(ym, ch, 0, fnum, block) + (m_am ? am_val : 0u);
    int32_t m_out = op_eval((mod->phase >> 9) + (uint32_t)fb_in, m_att, dm);
    mod->feedback[1] = mod->feedback[0];
    mod->feedback[0] = m_out;
    mod->last_out    = m_out;

    /* Carrier modulated by modulator output (FM index scaled to OPLL 10-bit phase) */
    uint32_t c_att = (uint32_t)car->eg_out + calc_ksl_tl(ym, ch, 1, fnum, block) + (c_am ? am_val : 0u);
    int32_t c_out = op_eval((car->phase >> 9) + (uint32_t)(m_out >> 1), c_att, dc);
    car->last_out = c_out;
    return c_out;
}

static void step_noise_lfsr(Ym2413 *ym) {
    /* 23-bit OPLL noise LFSR (taps 22 and 13/8, standard maximal-length poly) */
    uint32_t bit = ((ym->noise_lfsr >> 0) ^ (ym->noise_lfsr >> 14)) & 1u;
    ym->noise_lfsr = (ym->noise_lfsr >> 1) | (bit << 22);
}

static int32_t render_rhythm(Ym2413 *ym, uint32_t am_val) {
    int32_t sum = 0;
    (void)am_val;

    /* Advance PG & EG for channels 6, 7, 8 */
    for (int ch = 6; ch < 9; ch++) {
        const uint8_t *p = get_patch(ym, ch);
        uint32_t fnum  = ch_fnum(ym, ch);
        uint32_t block = ch_block(ym, ch);
        ym->slots[ch * 2].phase     += calc_pg_step(fnum, block, (uint8_t)(p[0] & 0x0Fu), 0, ym->pm_phase);
        ym->slots[ch * 2 + 1].phase += calc_pg_step(fnum, block, (uint8_t)(p[1] & 0x0Fu), 0, ym->pm_phase);
        step_eg_slot(ym, &ym->slots[ch * 2], ch, 0);
        step_eg_slot(ym, &ym->slots[ch * 2 + 1], ch, 1);
    }

    /* BD (ch 6 mod+car) */
    {
        Ym2413Slot *mod = &ym->slots[12];
        Ym2413Slot *car = &ym->slots[13];
        const uint8_t *p = get_patch(ym, 6);
        uint32_t fnum  = ch_fnum(ym, 6);
        uint32_t block = ch_block(ym, 6);
        uint8_t fb = (uint8_t)(p[3] & 0x07u);
        int32_t fb_in = fb ? ((mod->feedback[0] + mod->feedback[1]) >> (9 - fb)) : 0;
        uint32_t m_att = (uint32_t)mod->eg_out + calc_ksl_tl(ym, 6, 0, fnum, block);
        int32_t m_out = op_eval((mod->phase >> 9) + (uint32_t)fb_in, m_att, 0);
        mod->feedback[1] = mod->feedback[0];
        mod->feedback[0] = m_out;
        uint32_t c_att = (uint32_t)car->eg_out + calc_ksl_tl(ym, 6, 1, fnum, block);
        sum += op_eval((car->phase >> 9) + (uint32_t)(m_out >> 1), c_att, 0) * 2;
    }

    uint32_t p7m = ym->slots[14].phase >> 9;
    uint32_t p8c = ym->slots[17].phase >> 9;
    uint32_t rm_bit = ((((p7m >> 2) ^ (p7m >> 7)) & 1u) | (((p8c >> 3) ^ (p8c >> 5)) & 1u)) & 1u;
    uint32_t noise  = ym->noise_lfsr & 1u;

    /* HH (ch 7 mod) */
    {
        Ym2413Slot *hh = &ym->slots[14];
        uint32_t fnum  = ch_fnum(ym, 7);
        uint32_t block = ch_block(ym, 7);
        uint32_t att = (uint32_t)hh->eg_out + calc_ksl_tl(ym, 7, 0, fnum, block);
        uint32_t ph = (rm_bit ^ noise) ? 0xD0u : 0x34u;
        if (att < 127u) {
            sum += ((ph & 0x80u) ? -1 : 1) * (s_atten_lut[att] >> 2);
        }
    }

    /* SD (ch 7 car) */
    {
        Ym2413Slot *sd = &ym->slots[15];
        uint32_t fnum  = ch_fnum(ym, 7);
        uint32_t block = ch_block(ym, 7);
        uint32_t att = (uint32_t)sd->eg_out + calc_ksl_tl(ym, 7, 1, fnum, block);
        uint32_t b8 = (p7m >> 8) & 1u;
        if (att < 127u) {
            int32_t sgn = ((b8 ^ noise) ? -1 : 1);
            sum += sgn * (s_atten_lut[att] >> 1);
        }
    }

    /* TOM (ch 8 mod) */
    {
        Ym2413Slot *tom = &ym->slots[16];
        uint32_t fnum  = ch_fnum(ym, 8);
        uint32_t block = ch_block(ym, 8);
        uint32_t att = (uint32_t)tom->eg_out + calc_ksl_tl(ym, 8, 0, fnum, block);
        sum += op_eval(tom->phase >> 9, att, 0) * 2;
    }

    /* TC (ch 8 car) */
    {
        Ym2413Slot *tc = &ym->slots[17];
        uint32_t fnum  = ch_fnum(ym, 8);
        uint32_t block = ch_block(ym, 8);
        uint32_t att = (uint32_t)tc->eg_out + calc_ksl_tl(ym, 8, 1, fnum, block);
        if (att < 127u) {
            sum += (rm_bit ? -1 : 1) * (s_atten_lut[att] >> 2);
        }
    }

    return sum;
}

float ym2413_step_internal(Ym2413 *ym) {
    ym->eg_counter++;
    ym->am_phase += 1u;
    ym->pm_phase += 1u;
    step_noise_lfsr(ym);

    uint32_t am_val = am_value(ym->am_phase);
    int32_t sum = 0;
    int melody_count = ym->rhythm_mode ? 6 : YM2413_CHANNELS;
    for (int ch = 0; ch < melody_count; ch++) {
        sum += render_melody_ch(ym, ch, am_val);
    }
    if (ym->rhythm_mode) {
        sum += render_rhythm(ym, am_val);
    }

    /* Scale 9 channels (max ~2047 each) cleanly to normalized float */
    return (float)sum / 16384.0f;
}

float ym2413_render_sample(Ym2413 *ym, double clock_hz, double out_rate) {
    double step_rate = clock_hz / 72.0;
    ym->sample_accum += step_rate / out_rate;
    while (ym->sample_accum >= 1.0) {
        ym->sample_accum -= 1.0;
        ym->last_out = ym2413_step_internal(ym);
    }
    return ym->last_out;
}

#include "pokey.h"

#include <string.h>

/* AUDCx bits */
#define PK_NOTPOLY5    0x80u
#define PK_POLY4       0x40u
#define PK_PURE        0x20u
#define PK_VOLUME_ONLY 0x10u
#define PK_VOLUME_MASK 0x0Fu

/* AUDCTL bits */
#define PK_POLY9       0x80u
#define PK_CH1_HICLK   0x40u
#define PK_CH3_HICLK   0x20u
#define PK_CH12_JOINED 0x10u
#define PK_CH34_JOINED 0x08u
#define PK_CH1_FILTER  0x04u
#define PK_CH2_FILTER  0x02u
#define PK_CLK_15KHZ   0x01u

/* SKCTL bits */
#define PK_SK_RESET    0x03u

/* IRQ masks */
#define PK_IRQ_TIMR1   0x01u
#define PK_IRQ_TIMR2   0x02u
#define PK_IRQ_TIMR4   0x04u
#define PK_IRQ_SEROC   0x08u

/* SKSTAT error flags */
#define PK_SK_ERR_MASK 0xE0u

/* Prescalers for 1.7897725 MHz input clock */
#define PK_DIV_64      28
#define PK_DIV_15      114

/* LEGACY_LINEAR gain matching MAME pokey.cpp: 32767 / 11 / 4 */
#define PK_DEFAULT_GAIN (32767 / 11 / 4)

#define PK_POLY4_LEN   0x0000Fu
#define PK_POLY5_LEN   0x0001Fu
#define PK_POLY9_LEN   0x001FFu
#define PK_POLY17_LEN  0x1FFFFu

static uint8_t  g_poly_inited = 0u;
static uint32_t g_poly4[PK_POLY4_LEN];
static uint32_t g_poly5[PK_POLY5_LEN];
static uint32_t g_poly9[PK_POLY9_LEN];
static uint32_t g_poly17[PK_POLY17_LEN];

static const uint8_t k_int_mask[4] = {
    PK_IRQ_TIMR1,
    PK_IRQ_TIMR2,
    0u,
    PK_IRQ_TIMR4
};

static void poly_init_4_5(uint32_t *poly, int size) {
    uint32_t mask = (1u << size) - 1u;
    uint32_t lfsr = 0u;
    int xorbit = size - 1;
    for (uint32_t i = 0; i < mask; i++) {
        lfsr = (lfsr << 1) | (~((lfsr >> 2) ^ (lfsr >> xorbit)) & 1u);
        poly[i] = lfsr & mask;
    }
}

static void poly_init_9(uint32_t *poly) {
    uint32_t mask = PK_POLY9_LEN;
    uint32_t lfsr = mask;
    for (uint32_t i = 0; i < mask; i++) {
        uint32_t in = ((lfsr >> 0) ^ (lfsr >> 5)) & 1u;
        lfsr >>= 1;
        lfsr = (in << 8) | lfsr;
        poly[i] = lfsr;
    }
}

static void poly_init_17(uint32_t *poly) {
    uint32_t mask = PK_POLY17_LEN;
    uint32_t lfsr = mask;
    for (uint32_t i = 0; i < mask; i++) {
        uint32_t in8 = ((lfsr >> 8) ^ (lfsr >> 13)) & 1u;
        uint32_t in  = lfsr & 1u;
        lfsr >>= 1;
        lfsr = (lfsr & 0xFF7Fu) | (in8 << 7);
        lfsr = (in << 16) | lfsr;
        poly[i] = lfsr;
    }
}

static void pokey_ensure_tables(void) {
    if (g_poly_inited) return;
    poly_init_4_5(g_poly4, 4);
    poly_init_4_5(g_poly5, 5);
    poly_init_9(g_poly9);
    poly_init_17(g_poly17);
    g_poly_inited = 1u;
}

static inline void pokey_reset_chan(PokeyChannel *ch) {
    ch->counter    = (int32_t)(ch->audf ^ 0xFFu);
    ch->borrow_cnt = 0;
}

static inline void pokey_inc_chan(Pokey *p, int idx, int cycles) {
    PokeyChannel *ch = &p->ch[idx];
    ch->counter = (ch->counter + 1) & 0xFF;
    if (ch->counter == 0 && ch->borrow_cnt == 0) {
        ch->borrow_cnt = cycles;
        uint8_t im = k_int_mask[idx];
        if (p->irqen & im) {
            p->irqst |= im;
        }
    }
}

static inline int pokey_check_borrow(PokeyChannel *ch) {
    if (ch->borrow_cnt > 0) {
        ch->borrow_cnt--;
        return (ch->borrow_cnt == 0);
    }
    return 0;
}

static inline void pokey_update_raw(Pokey *p) {
    uint32_t sum = 0u;
    int32_t lin  = 0;
    for (int i = 0; i < 4; i++) {
        uint8_t audc = p->ch[i].audc;
        uint32_t vol = (((p->ch[i].output ^ p->ch[i].filter_sample) != 0u) || (audc & PK_VOLUME_ONLY))
            ? (uint32_t)(audc & PK_VOLUME_MASK)
            : 0u;
        sum |= vol << (i * 4);
        lin += (int32_t)vol;
    }
    lin *= PK_DEFAULT_GAIN;
    if (lin > 32767) lin = 32767;
    p->out_raw    = sum;
    p->out_linear = lin;
}

static inline void pokey_process_chan(Pokey *p, int idx) {
    PokeyChannel *ch = &p->ch[idx];
    if ((ch->audc & PK_NOTPOLY5) || (g_poly5[p->p5] & 1u)) {
        if (ch->audc & PK_PURE) {
            ch->output ^= 1u;
        } else if (ch->audc & PK_POLY4) {
            ch->output = (uint8_t)(g_poly4[p->p4] & 1u);
        } else if (p->audctl & PK_POLY9) {
            ch->output = (uint8_t)(g_poly9[p->p9] & 1u);
        } else {
            ch->output = (uint8_t)(g_poly17[p->p17] & 1u);
        }
    }
}

void pokey_reset(Pokey *p) {
    pokey_ensure_tables();
    memset(p, 0, sizeof(*p));
    for (int i = 0; i < 4; i++) {
        p->ch[i].counter       = 0xFF;
        p->ch[i].filter_sample = (i < 2) ? 1u : 0u;
    }
    p->skctl = 0u;
    p->irqst = PK_IRQ_SEROC;
    pokey_update_raw(p);
}

uint8_t pokey_read(Pokey *p, uint8_t reg) {
    switch (reg & 0x0Fu) {
        case 0x00u: case 0x01u: case 0x02u: case 0x03u:
        case 0x04u: case 0x05u: case 0x06u: case 0x07u:
            return 228u;

        case 0x08u: /* ALLPOT */
            if ((p->skctl & PK_SK_RESET) == 0u) {
                return p->allpot_latched;
            }
            p->allpot_latched = p->allpot_in;
            return p->allpot_in;

        case 0x09u: /* KBCODE */
            return 0xFFu;

        case 0x0Au: /* RANDOM */
            if (p->audctl & PK_POLY9) {
                return (uint8_t)(g_poly9[p->p9] & 0xFFu);
            }
            return (uint8_t)((g_poly17[p->p17] >> 8) & 0xFFu);

        case 0x0Du: /* SERIN */
            return 0xFFu;

        case 0x0Eu: /* IRQST (active-low on bus) */
            return (uint8_t)(p->irqst ^ 0xFFu);

        case 0x0Fu: /* SKSTAT (active-low on bus) */
            return (uint8_t)(p->skstat ^ 0xFFu);

        default:
            return 0xFFu;
    }
}

void pokey_write(Pokey *p, uint8_t reg, uint8_t val) {
    p->reg_writes++;
    switch (reg & 0x0Fu) {
        case 0x00u: p->ch[0].audf = val; break;
        case 0x01u: p->ch[0].audc = val; pokey_update_raw(p); break;
        case 0x02u: p->ch[1].audf = val; break;
        case 0x03u: p->ch[1].audc = val; pokey_update_raw(p); break;
        case 0x04u: p->ch[2].audf = val; break;
        case 0x05u: p->ch[2].audc = val; pokey_update_raw(p); break;
        case 0x06u: p->ch[3].audf = val; break;
        case 0x07u: p->ch[3].audc = val; pokey_update_raw(p); break;

        case 0x08u: /* AUDCTL */
            if (val != p->audctl) {
                p->audctl = val;
                pokey_update_raw(p);
            }
            break;

        case 0x09u: /* STIMER */
            for (int i = 0; i < 4; i++) {
                pokey_reset_chan(&p->ch[i]);
                p->ch[i].output        = 0u;
                p->ch[i].filter_sample = (i < 2) ? 1u : 0u;
            }
            pokey_update_raw(p);
            break;

        case 0x0Au: /* SKREST */
            p->skstat &= (uint8_t)~PK_SK_ERR_MASK;
            break;

        case 0x0Bu: /* POTGO (digital ALLPOT needs no capacitor scan) */
            break;

        case 0x0Eu: /* IRQEN */
            if (p->irqst & (uint8_t)~val) {
                p->irqst &= (uint8_t)(PK_IRQ_SEROC | val);
            }
            p->irqen = val;
            break;

        case 0x0Fu: /* SKCTL */
            if (val == p->skctl) break;
            p->skctl = val;
            if ((val & PK_SK_RESET) == 0u) {
                p->irqen  = 0u;
                p->irqst  = 0u;
                p->skstat &= (uint8_t)~PK_SK_ERR_MASK;
                p->p4     = 0u;
                p->p5     = 0u;
                p->p9     = 0u;
                p->p17    = 0u;
                p->clk28  = 0;
                p->clk114 = 0;
                pokey_update_raw(p);
            }
            break;

        default:
            break;
    }
}

static inline int pokey_step_one(Pokey *p) {
    int dirty = 0;

    if (p->skctl & PK_SK_RESET) {
        if (++p->p4 == PK_POLY4_LEN)   p->p4  = 0u;
        if (++p->p5 == PK_POLY5_LEN)   p->p5  = 0u;
        if (++p->p9 == PK_POLY9_LEN)   p->p9  = 0u;
        if (++p->p17 == PK_POLY17_LEN) p->p17 = 0u;

        int trig28  = 0;
        int trig114 = 0;
        if (++p->clk28 >= PK_DIV_64) {
            p->clk28 = 0;
            trig28 = 1;
        }
        if (++p->clk114 >= PK_DIV_15) {
            p->clk114 = 0;
            trig114 = 1;
        }

        int base_trig = (p->audctl & PK_CLK_15KHZ) ? trig114 : trig28;

        if (p->audctl & PK_CH1_HICLK) {
            pokey_inc_chan(p, 0, (p->audctl & PK_CH12_JOINED) ? 7 : 4);
        } else if (base_trig) {
            pokey_inc_chan(p, 0, 1);
        }

        if (p->audctl & PK_CH3_HICLK) {
            pokey_inc_chan(p, 2, (p->audctl & PK_CH34_JOINED) ? 7 : 4);
        } else if (base_trig) {
            pokey_inc_chan(p, 2, 1);
        }

        if (base_trig) {
            if (!(p->audctl & PK_CH12_JOINED)) {
                pokey_inc_chan(p, 1, 1);
            }
            if (!(p->audctl & PK_CH34_JOINED)) {
                pokey_inc_chan(p, 3, 1);
            }
        }
    }

    if (pokey_check_borrow(&p->ch[2])) {
        if (p->audctl & PK_CH34_JOINED) {
            pokey_inc_chan(p, 3, 1);
        } else {
            pokey_reset_chan(&p->ch[2]);
        }
        pokey_process_chan(p, 2);
        if (p->audctl & PK_CH1_FILTER) {
            p->ch[0].filter_sample = p->ch[0].output;
        } else {
            p->ch[0].filter_sample = 1u;
        }
        dirty = 1;
    }

    if (pokey_check_borrow(&p->ch[3])) {
        if (p->audctl & PK_CH34_JOINED) {
            pokey_reset_chan(&p->ch[2]);
        }
        pokey_reset_chan(&p->ch[3]);
        pokey_process_chan(p, 3);
        if (p->audctl & PK_CH2_FILTER) {
            p->ch[1].filter_sample = p->ch[1].output;
        } else {
            p->ch[1].filter_sample = 1u;
        }
        dirty = 1;
    }

    if (pokey_check_borrow(&p->ch[0])) {
        if (p->audctl & PK_CH12_JOINED) {
            pokey_inc_chan(p, 1, 1);
        } else {
            pokey_reset_chan(&p->ch[0]);
        }
        pokey_process_chan(p, 0);
        dirty = 1;
    }

    if (pokey_check_borrow(&p->ch[1])) {
        if (p->audctl & PK_CH12_JOINED) {
            pokey_reset_chan(&p->ch[0]);
        }
        pokey_reset_chan(&p->ch[1]);
        pokey_process_chan(p, 1);
        dirty = 1;
    }

    return dirty;
}

void pokey_step_clocks(Pokey *p, uint32_t clocks) {
    for (uint32_t i = 0; i < clocks; i++) {
        if (pokey_step_one(p)) {
            pokey_update_raw(p);
        }
    }
}

int32_t pokey_sample_linear(const Pokey *p) {
    return p->out_linear;
}

int64_t pokey_step_and_accum(Pokey *p, uint32_t clocks) {
    int64_t acc = 0;
    for (uint32_t i = 0; i < clocks; i++) {
        if (pokey_step_one(p)) {
            pokey_update_raw(p);
        }
        acc += (int64_t)p->out_linear;
    }
    return acc;
}

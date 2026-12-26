#include "cus30.h"

#include <string.h>

#define CUS30_INTERNAL_RATE 192000.0
#define CUS30_FRACBITS      19u
#define CUS30_HOLD_TIME     8
#define CUS30_MIX_RES       1024.0f /* 128 * 8 voices */

void cus30_reset(Cus30 *c) {
    memset(c, 0, sizeof(*c));
    for (int i = 0; i < 8; i++) {
        c->ch[i].noise_seed = 1;
    }
}

uint8_t cus30_read(const Cus30 *c, uint16_t off) {
    off &= 0x3FFu;
    if (off < 0x100u) {
        return c->waveram[off];
    }
    if (off < 0x140u) {
        uint16_t r = (uint16_t)(off - 0x100u);
        uint16_t ch = r >> 3;
        if ((r & 7u) == 5u) {
            return (uint8_t)((c->ch[ch].counter >> CUS30_FRACBITS) & 0x1Fu);
        }
        return c->soundregs[r];
    }
    return c->sharedram[off - 0x140u];
}

void cus30_write(Cus30 *c, uint16_t off, uint8_t val) {
    off &= 0x3FFu;
    if (off < 0x100u) {
        c->waveram[off] = val;
        return;
    }
    if (off >= 0x140u) {
        c->sharedram[off - 0x140u] = val;
        return;
    }

    uint16_t r = (uint16_t)(off - 0x100u);
    if (c->soundregs[r] == val) {
        return;
    }
    c->soundregs[r] = val;
    c->reg_writes++;

    unsigned ch_idx = (unsigned)(r >> 3);
    if (ch_idx >= 8u) {
        return;
    }
    Cus30Voice *v = &c->ch[ch_idx];
    switch (r & 7u) {
        case 0u:
            v->vol_l = (uint8_t)(val & 0x0Fu);
            break;
        case 1u:
            v->wave_sel = (uint8_t)((val >> 4) & 0x0Fu);
            /* fallthrough */
        case 2u:
        case 3u:
            v->frequency = ((uint32_t)(c->soundregs[ch_idx * 8u + 1u] & 0x0Fu) << 16)
                         | ((uint32_t)c->soundregs[ch_idx * 8u + 2u] << 8)
                         | (uint32_t)c->soundregs[ch_idx * 8u + 3u];
            break;
        case 4u:
            v->vol_r = (uint8_t)(val & 0x0Fu);
            c->ch[(ch_idx + 1u) & 7u].noise_sw = (uint8_t)((val >> 7) & 1u);
            break;
        default:
            break;
    }
}

static inline int cus30_waveform_sample(const Cus30 *c, uint16_t pos) {
    uint8_t byte = c->waveram[(pos >> 1) & 0xFFu];
    uint8_t nib = (pos & 1u) ? (uint8_t)(byte & 0x0Fu) : (uint8_t)(byte >> 4);
    return (int)nib - 8;
}

static void cus30_step_tick(Cus30 *c, int32_t *out_l, int32_t *out_r) {
    int32_t sum_l = 0;
    int32_t sum_r = 0;

    for (int i = 0; i < 8; i++) {
        Cus30Voice *v = &c->ch[i];
        int lv = v->vol_l;
        int rv = v->vol_r;
        if (lv == 0 && rv == 0) {
            continue;
        }

        if (v->noise_sw) {
            int32_t ld = 7 * (lv >> 1);
            int32_t rd = 7 * (rv >> 1);
            if (v->noise_state) {
                sum_l += ld;
                sum_r += rd;
            } else {
                sum_l -= ld;
                sum_r -= rd;
            }

            if (v->noise_hold > 0) {
                v->noise_hold--;
            } else {
                v->noise_hold = CUS30_HOLD_TIME;
                uint32_t delta = (v->frequency & 0xFFu) << 4;
                v->noise_counter += delta;
                int cnt = (int)(v->noise_counter >> 12);
                v->noise_counter &= 0xFFFu;
                for (; cnt > 0; cnt--) {
                    if ((v->noise_seed + 1) & 2) {
                        v->noise_state ^= 1u;
                    }
                    if (v->noise_seed & 1) {
                        v->noise_seed ^= 0x28000;
                    }
                    v->noise_seed >>= 1;
                }
            }
        } else {
            uint16_t pos = (uint16_t)(((uint16_t)v->wave_sel << 5)
                         | (uint16_t)((v->counter >> CUS30_FRACBITS) & 0x1Fu));
            int samp = cus30_waveform_sample(c, pos);
            sum_l += samp * lv;
            sum_r += samp * rv;
            v->counter += v->frequency;
        }
    }

    *out_l = sum_l;
    *out_r = sum_r;
}

void cus30_render_stereo(Cus30 *c, double out_rate, float *out_l, float *out_r) {
    int32_t acc_l = 0;
    int32_t acc_r = 0;
    int32_t ticks = 0;

    c->tick_accum += CUS30_INTERNAL_RATE / out_rate;
    while (c->tick_accum >= 1.0) {
        c->tick_accum -= 1.0;
        int32_t tl = 0, tr = 0;
        cus30_step_tick(c, &tl, &tr);
        c->last_l = tl;
        c->last_r = tr;
        acc_l += tl;
        acc_r += tr;
        ticks++;
    }

    float l = (ticks > 0) ? ((float)acc_l / (float)ticks) : (float)c->last_l;
    float r = (ticks > 0) ? ((float)acc_r / (float)ticks) : (float)c->last_r;
    /* MAME namcos1.cpp:1080-1081 stereo routing: L = 0.50, R = 0.50 */
    *out_l = l * (0.50f / CUS30_MIX_RES);
    *out_r = r * (0.50f / CUS30_MIX_RES);
}

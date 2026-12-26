#include "sn76489.h"

#include <string.h>

/* SN76489A parameters matching MAME src/devices/sound/sn76496.cpp:
 *   feedback_mask   = 0x10000
 *   whitenoise_tap1 = 0x04
 *   whitenoise_tap2 = 0x08
 *   negate          = false
 *   2 dB attenuation per step, 4 channels sharing 0x7FFF max output
 */
#define SN_FEEDBACK_MASK   0x10000u
#define SN_WHITENOISE_TAP1 0x04u
#define SN_WHITENOISE_TAP2 0x08u

void sn76489_init(Sn76489 *s) {
    memset(s, 0, sizeof(*s));
    double out = (double)(0x7FFF / 4);
    for (int i = 0; i < 15; i++) {
        s->vol_table[i] = (int32_t)out;
        out /= 1.258925412; /* 10^(2/20) = 2 dB per step */
    }
    s->vol_table[15] = 0;
    sn76489_reset(s);
}

void sn76489_reset(Sn76489 *s) {
    memset(&s->st, 0, sizeof(s->st));
    for (int i = 0; i < 8; i += 2) {
        s->st.regs[i] = 0u;
        s->st.regs[i + 1] = 0x0Fu;
    }
    for (int i = 0; i < 3; i++) {
        s->st.period[i] = 0x400;
        s->st.count[i] = 0;
        s->st.output[i] = 0u;
    }
    s->st.period[3] = 0x20;
    s->st.count[3] = 0;
    s->st.rng = SN_FEEDBACK_MASK;
    s->st.output[3] = (uint8_t)(s->st.rng & 1u);
}

void sn76489_write(Sn76489 *s, uint8_t data) {
    Sn76489State *st = &s->st;
    st->writes++;

    int r;
    if (data & 0x80u) {
        r = (data >> 4) & 7;
        st->last_reg = (uint8_t)r;
        st->regs[r] = (uint16_t)((st->regs[r] & 0x3F0u) | (data & 0x0Fu));
    } else {
        r = st->last_reg & 7;
    }

    int c = r >> 1;
    switch (r) {
        case 0:
        case 2:
        case 4:
            if ((data & 0x80u) == 0u) {
                st->regs[r] = (uint16_t)((st->regs[r] & 0x0Fu) | ((uint16_t)(data & 0x3Fu) << 4));
            }
            st->period[c] = (st->regs[r] != 0u) ? (int32_t)st->regs[r] : 0x400;
            if (r == 4 && (st->regs[6] & 0x03u) == 0x03u) {
                st->period[3] = st->period[2] << 1;
            }
            break;

        case 1:
        case 3:
        case 5:
        case 7:
            if ((data & 0x80u) == 0u) {
                st->regs[r] = (uint16_t)((st->regs[r] & 0x3F0u) | (data & 0x0Fu));
            }
            break;

        case 6: {
            if ((data & 0x80u) == 0u) {
                st->regs[r] = (uint16_t)((st->regs[r] & 0x3F0u) | (data & 0x0Fu));
            }
            uint32_t n = st->regs[6];
            if ((n & 3u) == 3u) {
                st->period[3] = st->period[2] << 1;
            } else {
                st->period[3] = 1 << (5 + (n & 3u));
            }
            st->rng = SN_FEEDBACK_MASK;
            st->output[3] = (uint8_t)(st->rng & 1u);
            break;
        }
    }
}

int32_t sn76489_step(Sn76489 *s) {
    Sn76489State *st = &s->st;

    for (int i = 0; i < 3; i++) {
        st->count[i]--;
        if (st->count[i] <= 0) {
            st->output[i] ^= 1u;
            st->count[i] = st->period[i];
        }
    }

    st->count[3]--;
    if (st->count[3] <= 0) {
        int tap1 = (st->rng & SN_WHITENOISE_TAP1) != 0u;
        int tap2 = ((st->rng & SN_WHITENOISE_TAP2) != 0u) && ((st->regs[6] & 0x04u) != 0u);
        st->rng >>= 1;
        if (tap1 != tap2) {
            st->rng |= SN_FEEDBACK_MASK;
        }
        st->output[3] = (uint8_t)(st->rng & 1u);
        st->count[3] = st->period[3];
    }

    int32_t out = 0;
    for (int i = 0; i < 3; i++) {
        int32_t v = s->vol_table[st->regs[i * 2 + 1] & 0x0Fu];
        if (st->period[i] == 1) {
            /* Ultrasonic carrier (period=1) used as a volume DAC by Choplifter's
             * voice routines (0x0C0D): emit the band-limited 50% duty-cycle average. */
            out += v >> 1;
        } else {
            out += st->output[i] ? v : 0;
        }
    }
    out += st->output[3] ? s->vol_table[st->regs[7] & 0x0Fu] : 0;
    return out;
}

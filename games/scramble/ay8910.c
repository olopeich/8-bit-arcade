#include "ay8910.h"

#include <string.h>

/* Classic logarithmic AY-3-8910 volume table (normalized to 0..1) */
static const float k_ay_vol[16] = {
    0.000000f, 0.010380f, 0.014685f, 0.020776f,
    0.029392f, 0.041579f, 0.058821f, 0.083213f,
    0.117714f, 0.166524f, 0.235574f, 0.333252f,
    0.471447f, 0.666927f, 0.943451f, 1.000000f
};

void ay8910_init(AY8910 *ay, uint32_t clock_hz) {
    memset(ay, 0, sizeof(*ay));
    ay->clock_hz = clock_hz;
    ay->noise_rng = 1u;
    ay->env_volume = 0;
}

void ay8910_reset(AY8910 *ay) {
    AyPortReadCb  par = ay->port_a_r;
    AyPortReadCb  pbr = ay->port_b_r;
    AyPortWriteCb paw = ay->port_a_w;
    AyPortWriteCb pbw = ay->port_b_w;
    void *u = ay->user;
    uint32_t clk = ay->clock_hz;
    memset(ay, 0, sizeof(*ay));
    ay->clock_hz = clk;
    ay->noise_rng = 1u;
    ay->port_a_r = par;
    ay->port_b_r = pbr;
    ay->port_a_w = paw;
    ay->port_b_w = pbw;
    ay->user = u;
}

void ay8910_write_addr(AY8910 *ay, uint8_t addr) {
    ay->addr_latch = addr & 0x0Fu;
}

static void start_envelope(AY8910 *ay, uint8_t shape) {
    ay->env_continue  = (shape & 0x08u) ? 1u : 0u;
    ay->env_attack    = (shape & 0x04u) ? 1u : 0u;
    ay->env_alternate = (shape & 0x02u) ? 1u : 0u;
    ay->env_hold      = (shape & 0x01u) ? 1u : 0u;
    ay->env_holding   = 0u;
    ay->env_count     = 0u;
    ay->env_step      = ay->env_attack ? 0 : 15;
    ay->env_volume    = (uint8_t)ay->env_step;
}

void ay8910_write_data(AY8910 *ay, uint8_t data) {
    uint8_t reg = ay->addr_latch & 0x0Fu;
    switch (reg) {
        case 1: case 3: case 5: data &= 0x0Fu; break;
        case 6: data &= 0x1Fu; break;
        case 8: case 9: case 10: data &= 0x1Fu; break;
        case 13:
            data &= 0x0Fu;
            start_envelope(ay, data);
            break;
        case 14:
            if (ay->port_a_w) {
                ay->port_a_w(ay->user, data);
            }
            break;
        case 15:
            if (ay->port_b_w) {
                ay->port_b_w(ay->user, data);
            }
            break;
        default:
            break;
    }
    ay->regs[reg] = data;
}

uint8_t ay8910_read_data(const AY8910 *ay) {
    uint8_t reg = ay->addr_latch & 0x0Fu;
    if (reg == 14u && ay->port_a_r && !(ay->regs[7] & 0x40u)) {
        return ay->port_a_r(ay->user);
    }
    if (reg == 15u && ay->port_b_r && !(ay->regs[7] & 0x80u)) {
        return ay->port_b_r(ay->user);
    }
    return ay->regs[reg];
}

static void ay_step_tick(AY8910 *ay) {
    /* Tone channels A, B, C: period = 1..4095 */
    for (int ch = 0; ch < 3; ch++) {
        uint32_t period = (uint32_t)ay->regs[ch * 2] |
                          ((uint32_t)(ay->regs[ch * 2 + 1] & 0x0Fu) << 8);
        if (period == 0u) period = 1u;
        ay->tone_count[ch]++;
        if (ay->tone_count[ch] >= period) {
            ay->tone_count[ch] = 0u;
            ay->tone_out[ch] ^= 1u;
        }
    }

    /* Noise generator: half-rate relative to tone tick */
    uint32_t nper = (uint32_t)(ay->regs[6] & 0x1Fu) * 2u;
    if (nper == 0u) nper = 2u;
    ay->noise_count++;
    if (ay->noise_count >= nper) {
        ay->noise_count = 0u;
        uint32_t bit = ((ay->noise_rng & 1u) ^ ((ay->noise_rng >> 3) & 1u)) & 1u;
        ay->noise_rng = (ay->noise_rng >> 1) | (bit << 16);
        ay->noise_out = (uint8_t)(ay->noise_rng & 1u);
    }

    /* Hardware envelope generator: 16 steps */
    if (!ay->env_holding) {
        uint32_t eper = ((uint32_t)ay->regs[11] | ((uint32_t)ay->regs[12] << 8)) * 2u;
        if (eper == 0u) eper = 2u;
        ay->env_count++;
        if (ay->env_count >= eper) {
            ay->env_count = 0u;
            if (ay->env_attack) {
                ay->env_step++;
                if (ay->env_step > 15) {
                    if (!ay->env_continue) {
                        ay->env_step = 0;
                        ay->env_holding = 1u;
                    } else if (ay->env_hold) {
                        ay->env_step = ay->env_alternate ? 0 : 15;
                        ay->env_holding = 1u;
                    } else if (ay->env_alternate) {
                        ay->env_attack = 0u;
                        ay->env_step = 15;
                    } else {
                        ay->env_step = 0;
                    }
                }
            } else {
                ay->env_step--;
                if (ay->env_step < 0) {
                    if (!ay->env_continue || ay->env_hold) {
                        ay->env_step = (ay->env_continue && ay->env_alternate) ? 15 : 0;
                        ay->env_holding = 1u;
                    } else if (ay->env_alternate) {
                        ay->env_attack = 1u;
                        ay->env_step = 0;
                    } else {
                        ay->env_step = 15;
                    }
                }
            }
            ay->env_volume = (uint8_t)ay->env_step;
        }
    }
}

void ay8910_sample_channels(AY8910 *ay, double sample_rate, float out_ch[3]) {
    /* Advance core by (clock_hz / 8) / sample_rate ticks */
    double ticks_per_sample = ((double)ay->clock_hz / 8.0) / sample_rate;
    ay->tick_accum += ticks_per_sample;
    int steps = (int)ay->tick_accum;
    if (steps > 0) {
        ay->tick_accum -= (double)steps;
        for (int i = 0; i < steps; i++) {
            ay_step_tick(ay);
        }
    }

    uint8_t mixer = ay->regs[7];
    for (int ch = 0; ch < 3; ch++) {
        int tone_en  = ((mixer >> ch) & 1u) == 0u;
        int noise_en = ((mixer >> (ch + 3)) & 1u) == 0u;
        int out = 1;
        if (tone_en)  out &= (int)ay->tone_out[ch];
        if (noise_en) out &= (int)ay->noise_out;
        if (out) {
            uint8_t vreg = ay->regs[8 + ch];
            uint8_t vidx = (vreg & 0x10u) ? ay->env_volume : (vreg & 0x0Fu);
            out_ch[ch] = k_ay_vol[vidx & 0x0Fu];
        } else {
            out_ch[ch] = 0.0f;
        }
    }
}

float ay8910_sample(AY8910 *ay, double sample_rate) {
    float ch[3];
    ay8910_sample_channels(ay, sample_rate, ch);
    return (ch[0] + ch[1] + ch[2]) * (1.0f / 3.0f);
}

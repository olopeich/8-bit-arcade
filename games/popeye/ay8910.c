#include "ay8910.h"

#include <string.h>

/* AY-3-8910 unipolar DAC table with 2 kOhm external pull-down load
 * (matching AY8910_RESISTOR_OUTPUT / nl_popeye.cpp R52/R53, R55/R56, R58/R59).
 * Output is normalized to 0.0..1.0 per channel.
 */
static const float k_ay_vol[16] = {
    0.000000f, 0.013672f, 0.020508f, 0.029297f,
    0.042969f, 0.062500f, 0.087891f, 0.138672f,
    0.167969f, 0.263672f, 0.353516f, 0.449219f,
    0.589844f, 0.728516f, 0.875000f, 1.000000f
};

void ay8910_init(AY8910 *ay, uint32_t clock_hz) {
    memset(ay, 0, sizeof(*ay));
    ay->clock_hz = clock_hz;
    ay->noise_rng = 1u;
    ay->env_volume = 0;
}

void ay8910_reset(AY8910 *ay) {
    AyPortReadCb  ra = ay->port_a_r;
    AyPortReadCb  rb = ay->port_b_r;
    AyPortWriteCb pa = ay->port_a_w;
    AyPortWriteCb pb = ay->port_b_w;
    void *u = ay->user;
    uint32_t clk = ay->clock_hz;
    memset(ay, 0, sizeof(*ay));
    ay->clock_hz = clk;
    ay->noise_rng = 1u;
    ay->port_a_r = ra;
    ay->port_b_r = rb;
    ay->port_a_w = pa;
    ay->port_b_w = pb;
    ay->user = u;
}

void ay8910_write_addr(AY8910 *ay, uint8_t addr) {
    ay->addr_latch = (uint8_t)(addr & 0x0Fu);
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
    uint8_t reg = (uint8_t)(ay->addr_latch & 0x0Fu);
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
    uint8_t reg = (uint8_t)(ay->addr_latch & 0x0Fu);
    if (reg == 14u && ay->port_a_r) {
        return ay->port_a_r(ay->user);
    }
    if (reg == 15u && ay->port_b_r) {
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

void ay8910_sample_channels(AY8910 *ay, double sample_rate, float out[3]) {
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
        int level = 1;
        if (tone_en)  level &= (int)ay->tone_out[ch];
        if (noise_en) level &= (int)ay->noise_out;

        uint8_t amp_reg = ay->regs[8 + ch];
        float vol = (amp_reg & 0x10u) ? k_ay_vol[ay->env_volume & 0x0Fu]
                                      : k_ay_vol[amp_reg & 0x0Fu];
        out[ch] = level ? vol : 0.0f;
    }
}

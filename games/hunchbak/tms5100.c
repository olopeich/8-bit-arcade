#include "tms5100.h"

#include <string.h>

/* Clean-room Texas Instruments TMS5100 (TMC0281A) implementation (BSD-3-Clause).
 * Reference specification: MAME src/devices/sound/tms5110.cpp & tms5110r.hxx.
 */

enum {
    CTL_STATE_INPUT             = 0,
    CTL_STATE_TTALK_OUTPUT      = 1,
    CTL_STATE_NEXT_TTALK_OUTPUT = 2,
    CTL_STATE_OUTPUT            = 3,
    CTL_STATE_NEXT_OUTPUT       = 4
};

enum {
    CMD_RESET        = 0,
    CMD_LOAD_ADDRESS = 2,
    CMD_OUTPUT       = 4,
    CMD_SPKSLOW      = 6,
    CMD_READ_BIT     = 8,
    CMD_SPEAK        = 10,
    CMD_READ_BRANCH  = 12,
    CMD_TEST_TALK    = 14
};

/* TMS5100 (TMC0281A) patent/decap coefficient tables (from tms5110r.hxx) */
static const int16_t k_energy_table[16] = {
    0,  0,  1,  1,  2,  3,  5,  7,
    10, 15, 21, 30, 43, 61, 86, 0
};

static const int16_t k_pitch_table[32] = {
    0,   41,  43,  45,  47,  49,  51,  53,
    55,  58,  60,  63,  66,  70,  73,  76,
    79,  83,  87,  90,  94,  99, 103, 107,
    112, 118, 123, 129, 134, 140, 147, 153
};

static const uint8_t k_bits[10] = { 5, 5, 4, 4, 4, 4, 4, 3, 3, 3 };

static const int16_t k_coeff_table[10][32] = {
    /* K1 (5 bits) */
    { -501, -497, -493, -488, -480, -471, -460, -446,
      -427, -405, -378, -344, -305, -259, -206, -148,
       -86,  -21,   45,  110,  171,  227,  277,  320,
       357,  388,  413,  434,  451,  464,  474,  498 },
    /* K2 (5 bits) */
    { -349, -328, -305, -280, -252, -223, -192, -158,
      -124,  -88,  -51,  -14,   23,   60,   97,  133,
       167,  199,  230,  259,  286,  310,  333,  354,
       372,  389,  404,  417,  429,  439,  449,  506 },
    /* K3 (4 bits) */
    { -397, -365, -327, -282, -229, -170, -104,  -36,
        35,  104,  169,  228,  281,  326,  364,  396 },
    /* K4 (4 bits) */
    { -369, -334, -293, -245, -191, -131,  -67,   -1,
        64,  128,  188,  243,  291,  332,  367,  397 },
    /* K5 (4 bits) */
    { -319, -286, -250, -211, -168, -122,  -74,  -25,
        24,   73,  121,  167,  210,  249,  285,  318 },
    /* K6 (4 bits) */
    { -290, -252, -209, -163, -114,  -62,   -9,   44,
        97,  147,  194,  238,  278,  313,  344,  371 },
    /* K7 (4 bits) */
    { -291, -256, -216, -174, -128,  -80,  -31,   19,
        69,  117,  163,  206,  246,  283,  316,  345 },
    /* K8 (3 bits) */
    { -218, -133,  -38,   59,  152,  235,  305,  361 },
    /* K9 (3 bits) */
    { -226, -157,  -82,   -3,   76,  151,  220,  280 },
    /* K10 (3 bits) */
    { -179, -122,  -61,    1,   62,  123,  179,  231 }
};

static const int8_t k_chirp_table[52] = {
    0x00, 0x2A, (int8_t)0xD4, 0x32, (int8_t)0xB2, 0x12, 0x25, 0x14,
    0x02, (int8_t)0xE1, (int8_t)0xC5, 0x02, 0x5F, 0x5A, 0x05, 0x0F,
    0x26, (int8_t)0xFC, (int8_t)0xA5, (int8_t)0xA5, (int8_t)0xD6, (int8_t)0xDD, (int8_t)0xDC, (int8_t)0xFC,
    0x25, 0x2B, 0x22, 0x21, 0x0F, (int8_t)0xFF, (int8_t)0xF8, (int8_t)0xEE,
    (int8_t)0xED, (int8_t)0xEF, (int8_t)0xF7, (int8_t)0xF6, (int8_t)0xFA, 0x00, 0x03, 0x02,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00
};

static const uint8_t k_interp_shift[8] = { 0, 3, 3, 3, 2, 2, 1, 1 };

static int read_bits(TMS5100 *t, int count) {
    int val = 0;
    if (!t->read_bit) {
        return 0;
    }
    for (int i = 0; i < count; i++) {
        val = (val << 1) | (t->read_bit(t->read_ctx) & 1);
    }
    return val;
}

static void perform_dummy_read(TMS5100 *t) {
    if (t->schedule_dummy_read) {
        (void)read_bits(t, 1);
        t->schedule_dummy_read = 0u;
    }
}

static void chip_core_reset(TMS5100 *t) {
    t->spen = 0u;
    t->talk = 0u;
    t->talkd = 0u;
    t->ctl_pins = 0u;
    t->ctl_state = CTL_STATE_INPUT;
    t->ctl_buffer = 0u;
    t->pdc = 0u;
    t->rng = 0x1FFFu;
    t->excitation = 0;

    t->new_energy_idx = 0u;
    t->new_pitch_idx = 0u;
    memset(t->new_k_idx, 0, sizeof(t->new_k_idx));

    t->current_energy = 0;
    t->previous_energy = 0;
    t->current_pitch = 0;
    memset(t->current_k, 0, sizeof(t->current_k));

    t->inhibit = 1u;
    t->subcycle = 0u;
    t->subc_reload = 1u;
    t->pc = 0u;
    t->ip = 0u;
    t->pitch_count = 0u;
    t->pitch_zero = 0u;
    t->zpar = 0u;
    t->uv_zpar = 0u;
    t->olde = 1u;
    t->oldp = 1u;

    memset(t->u, 0, sizeof(t->u));
    memset(t->x, 0, sizeof(t->x));

    /* CVS drives TMS5100 via external serial data callback (no internal VSM dummy read) */
    t->schedule_dummy_read = 0u;
    t->next_is_address = 0u;
    t->vsm_addr = 0u;
    t->addr_bit = 0u;
}

void tms5100_init(TMS5100 *t, Tms5100ReadBitCb read_bit, void *ctx) {
    memset(t, 0, sizeof(*t));
    t->read_bit = read_bit;
    t->read_ctx = ctx;
    chip_core_reset(t);
}

void tms5100_reset(TMS5100 *t) {
    Tms5100ReadBitCb cb = t->read_bit;
    void *ctx = t->read_ctx;
    memset(t, 0, sizeof(*t));
    t->read_bit = cb;
    t->read_ctx = ctx;
    chip_core_reset(t);
}

void tms5100_ctl_w(TMS5100 *t, uint8_t data) {
    t->ctl_pins = (uint8_t)(data & 0x0Fu);
}

int tms5100_talk_status(const TMS5100 *t) {
    return (t->spen | t->talkd) ? 1 : 0;
}

uint8_t tms5100_ctl_r(const TMS5100 *t) {
    if (t->ctl_state == CTL_STATE_TTALK_OUTPUT) {
        return (uint8_t)tms5100_talk_status(t);
    }
    if (t->ctl_state == CTL_STATE_OUTPUT) {
        return t->ctl_buffer;
    }
    return t->ctl_pins;
}

void tms5100_pdc_w(TMS5100 *t, int state) {
    uint8_t st = state ? 1u : 0u;
    if (t->pdc == st) {
        return;
    }
    t->pdc = st;
    if (st != 0u) {
        return; /* Falling edge 1 -> 0 latches command */
    }

    switch (t->ctl_state) {
        case CTL_STATE_INPUT:
            break;
        case CTL_STATE_NEXT_TTALK_OUTPUT:
            t->ctl_state = CTL_STATE_TTALK_OUTPUT;
            return;
        case CTL_STATE_TTALK_OUTPUT:
            t->ctl_state = CTL_STATE_INPUT;
            return;
        case CTL_STATE_NEXT_OUTPUT:
            t->ctl_state = CTL_STATE_OUTPUT;
            return;
        case CTL_STATE_OUTPUT:
            t->ctl_state = CTL_STATE_INPUT;
            return;
        default:
            t->ctl_state = CTL_STATE_INPUT;
            break;
    }

    if (t->next_is_address) {
        t->next_is_address = 0u;
        t->vsm_addr = (uint16_t)(t->vsm_addr | ((uint16_t)(t->ctl_pins & 0x0Fu) << t->addr_bit));
        t->addr_bit = (uint8_t)((t->addr_bit + 4u) % 12u);
        t->schedule_dummy_read = 1u;
        return;
    }

    switch (t->ctl_pins & 0x0Eu) {
        case CMD_RESET:
            perform_dummy_read(t);
            chip_core_reset(t);
            break;
        case CMD_LOAD_ADDRESS:
            t->next_is_address = 1u;
            break;
        case CMD_OUTPUT:
            t->ctl_state = CTL_STATE_NEXT_OUTPUT;
            break;
        case CMD_SPKSLOW:
            perform_dummy_read(t);
            t->spen = 1u;
            t->talk = 1u;
            t->zpar = 1u;
            t->uv_zpar = 1u;
            t->olde = 1u;
            t->oldp = 1u;
            t->subc_reload = 0u;
            t->speak_triggers++;
            break;
        case CMD_READ_BIT:
            if (t->schedule_dummy_read) {
                perform_dummy_read(t);
            } else {
                t->ctl_buffer = (uint8_t)(((t->ctl_buffer >> 1) | ((uint8_t)read_bits(t, 1) << 3)) & 0x0Fu);
            }
            break;
        case CMD_SPEAK:
            perform_dummy_read(t);
            t->spen = 1u;
            t->talk = 1u;
            t->zpar = 1u;
            t->uv_zpar = 1u;
            t->olde = 1u;
            t->oldp = 1u;
            t->subc_reload = 1u;
            t->speak_triggers++;
            break;
        case CMD_READ_BRANCH:
            t->schedule_dummy_read = 0u;
            break;
        case CMD_TEST_TALK:
            t->ctl_state = CTL_STATE_NEXT_TTALK_OUTPUT;
            break;
        default:
            break;
    }
}

static void parse_frame(TMS5100 *t) {
    t->uv_zpar = 0u;
    t->zpar = 0u;

    t->new_energy_idx = (uint8_t)read_bits(t, 4);
    if (t->new_energy_idx == 0u || t->new_energy_idx == 15u) {
        return;
    }

    int rep_flag = read_bits(t, 1);
    t->new_pitch_idx = (uint8_t)read_bits(t, 5);
    t->uv_zpar = (t->new_pitch_idx == 0u) ? 1u : 0u;
    if (rep_flag) {
        return;
    }

    for (int i = 0; i < 4; i++) {
        t->new_k_idx[i] = (uint8_t)read_bits(t, k_bits[i]);
    }
    if (t->new_pitch_idx == 0u) {
        return;
    }
    for (int i = 4; i < 10; i++) {
        t->new_k_idx[i] = (uint8_t)read_bits(t, k_bits[i]);
    }
}

static int32_t matrix_multiply(int32_t a, int32_t b) {
    while (a > 511)    a -= 1024;
    while (a < -512)   a += 1024;
    while (b > 16383)  b -= 32768;
    while (b < -16384) b += 32768;
    return (a * b) >> 9;
}

static int32_t lattice_filter(TMS5100 *t) {
    t->u[10] = matrix_multiply(t->previous_energy, ((int32_t)t->excitation) << 6);
    for (int i = 9; i >= 0; i--) {
        t->u[i] = t->u[i + 1] - matrix_multiply(t->current_k[i], t->x[i]);
    }
    for (int i = 9; i >= 1; i--) {
        t->x[i] = t->x[i - 1] + matrix_multiply(t->current_k[i - 1], t->u[i - 1]);
    }
    t->x[0] = t->u[0];
    t->previous_energy = t->current_energy;
    return t->u[0];
}

static int16_t clip_analog(int32_t s) {
    if (s > 2047)  s = 2047;
    if (s < -2048) s = -2048;
    s &= ~0x0F;
    uint16_t us = (uint16_t)s;
    return (int16_t)((us << 4) | ((us & 0x07F0u) >> 3) | ((us & 0x0400u) >> 10));
}

int16_t tms5100_step_sample(TMS5100 *t) {
    int16_t out_sample = -1;

    if (t->talkd) {
        t->active_samples++;
        if (t->ip == 0u && t->pc == 12u && t->subcycle == 1u) {
            parse_frame(t);

            if (t->new_energy_idx == 15u) {
                t->talk = 0u;
                t->spen = 0u;
            }

            int new_silence  = (t->new_energy_idx == 0u);
            int new_unvoiced = (t->new_pitch_idx == 0u);
            if ((!t->oldp && new_unvoiced) ||
                (t->oldp && !new_unvoiced) ||
                (t->olde && !new_silence)) {
                t->inhibit = 1u;
            } else {
                t->inhibit = 0u;
            }
        } else {
            int inhibit_state = (t->inhibit && t->ip != 0u) ? 1 : 0;
            if (t->subcycle == 2u) {
                int sh = (int)k_interp_shift[t->ip & 7u];
                int mul = 1 - inhibit_state;
                switch (t->pc) {
                    case 0:
                        if (t->ip == 0u) {
                            t->pitch_zero = 0u;
                        }
                        t->current_energy = (t->current_energy +
                            (((int32_t)k_energy_table[t->new_energy_idx & 15u] - t->current_energy) * mul >> sh))
                            * (1 - (int)t->zpar);
                        break;
                    case 1:
                        t->current_pitch = (t->current_pitch +
                            (((int32_t)k_pitch_table[t->new_pitch_idx & 31u] - t->current_pitch) * mul >> sh))
                            * (1 - (int)t->zpar);
                        break;
                    case 2: case 3: case 4: case 5: case 6:
                    case 7: case 8: case 9: case 10: case 11: {
                        int idx = (int)t->pc - 2;
                        int z = (idx < 4) ? (int)t->zpar : (int)t->uv_zpar;
                        int32_t target = (int32_t)k_coeff_table[idx][t->new_k_idx[idx] & 31u];
                        t->current_k[idx] = (t->current_k[idx] +
                            ((target - t->current_k[idx]) * mul >> sh)) * (1 - z);
                        break;
                    }
                    default:
                        break;
                }
            }
        }

        if (t->oldp) {
            t->excitation = (t->rng & 1u) ? (int8_t)(-64) : (int8_t)(64);
        } else {
            uint16_t ci = (t->pitch_count >= 51u) ? 51u : t->pitch_count;
            t->excitation = k_chirp_table[ci];
        }

        for (int i = 0; i < 20; i++) {
            uint16_t bitout = (uint16_t)(((t->rng >> 12) ^ (t->rng >> 3) ^
                                          (t->rng >> 2) ^ t->rng) & 1u);
            t->rng = (uint16_t)((t->rng << 1) | bitout);
        }

        int32_t s = lattice_filter(t);
        while (s > 16383)  s -= 32768;
        while (s < -16384) s += 32768;
        out_sample = clip_analog(s);

        t->subcycle++;
        if (t->subcycle == 2u && t->pc == 12u) {
            if (t->ip == 7u && t->inhibit) {
                t->pitch_zero = 1u;
            }
            if (t->ip == 7u) {
                t->olde = (t->new_energy_idx == 0u) ? 1u : 0u;
                t->oldp = (t->new_pitch_idx == 0u) ? 1u : 0u;
                t->talkd = t->talk;
                if (!t->talk && t->spen) {
                    t->talk = 1u;
                }
            }
            t->subcycle = t->subc_reload;
            t->pc = 0u;
            t->ip = (uint8_t)((t->ip + 1u) & 7u);
        } else if (t->subcycle == 3u) {
            t->subcycle = t->subc_reload;
            t->pc++;
        }
        t->pitch_count++;
        if ((int32_t)t->pitch_count >= t->current_pitch || t->pitch_zero) {
            t->pitch_count = 0u;
        }
        t->pitch_count &= 0x01FFu;
    } else {
        t->subcycle++;
        if (t->subcycle == 2u && t->pc == 12u) {
            if (t->ip == 7u) {
                t->talkd = t->talk;
                if (!t->talk && t->spen) {
                    t->talk = 1u;
                }
            }
            t->subcycle = t->subc_reload;
            t->pc = 0u;
            t->ip = (uint8_t)((t->ip + 1u) & 7u);
        } else if (t->subcycle == 3u) {
            t->subcycle = t->subc_reload;
            t->pc++;
        }
    }

    return out_sample;
}

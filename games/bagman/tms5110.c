#include "tms5110.h"

#include <string.h>

/* Clean-room Texas Instruments TMS5110A + TMSPROM implementation (BSD-3-Clause).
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

/* TMS5110A coefficient tables (verified against TI chip PROMOUT / decap) */
static const int16_t k_energy_table[16] = {
    0, 1, 2, 3, 4, 6, 8, 11,
    16, 23, 33, 47, 63, 85, 114, 0
};

static const int16_t k_pitch_table[32] = {
    0,  15,  16,  17,  19,  21,  22,  25,
    26, 29,  32,  36,  40,  42,  46,  50,
    55, 60,  64,  68,  72,  76,  80,  84,
    86, 93, 101, 110, 120, 132, 144, 159
};

static const uint8_t k_bits[10] = { 5, 5, 4, 4, 4, 4, 4, 3, 3, 3 };

static const int16_t k_coeff_table[10][32] = {
    /* K1 (5 bits) */
    { -501, -498, -497, -495, -493, -491, -488, -482,
      -478, -474, -469, -464, -459, -452, -445, -437,
      -412, -380, -339, -288, -227, -158,  -81,   -1,
        80,  157,  226,  287,  337,  379,  411,  436 },
    /* K2 (5 bits) */
    { -328, -303, -274, -244, -211, -175, -138,  -99,
       -59,  -18,   24,   64,  105,  143,  180,  215,
       248,  278,  306,  331,  354,  374,  392,  408,
       422,  435,  445,  455,  463,  470,  476,  506 },
    /* K3 (4 bits) */
    { -441, -387, -333, -279, -225, -171, -117,  -63,
        -9,   45,   98,  152,  206,  260,  314,  368 },
    /* K4 (4 bits) */
    { -328, -273, -217, -161, -106,  -50,    5,   61,
       116,  172,  228,  283,  339,  394,  450,  506 },
    /* K5 (4 bits) */
    { -328, -282, -235, -189, -142,  -96,  -50,   -3,
        43,   90,  136,  182,  229,  275,  322,  368 },
    /* K6 (4 bits) */
    { -256, -212, -168, -123,  -79,  -35,   10,   54,
        98,  143,  187,  232,  276,  320,  365,  409 },
    /* K7 (4 bits) */
    { -308, -260, -212, -164, -117,  -69,  -21,   27,
        75,  122,  170,  218,  266,  314,  361,  409 },
    /* K8 (3 bits) */
    { -256, -161,  -66,   29,  124,  219,  314,  409 },
    /* K9 (3 bits) */
    { -256, -176,  -96,  -15,   65,  146,  226,  307 },
    /* K10 (3 bits) */
    { -205, -132,  -59,   14,   87,  160,  234,  307 }
};

static const uint8_t k_chirp_table[52] = {
    0x00, 0x03, 0x0F, 0x28, 0x4C, 0x6C, 0x71, 0x50,
    0x25, 0x26, 0x4C, 0x44, 0x1A, 0x32, 0x3B, 0x13,
    0x37, 0x1A, 0x25, 0x1F, 0x1D, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00
};

static const uint8_t k_interp_shift[8] = { 0, 3, 3, 3, 2, 2, 1, 1 };

static void prom_m0_w(TMS5110A *t, int state) {
    int st = state ? 1 : 0;
    if (t->prom_m0 && !st) {
        t->prom_rom_addr = (uint16_t)((t->prom_rom_addr + 1u) & t->rom_mask);
    }
    t->prom_m0 = (uint8_t)st;
}

static uint8_t read_bit_from_prom(TMS5110A *t) {
    /* M0 pulse: 1 -> 0 advances address before sampling current bit */
    prom_m0_w(t, 1);
    prom_m0_w(t, 0);
    if (!t->speech_rom) {
        return 0u;
    }
    uint32_t idx = (uint32_t)t->prom_base_addr + (uint32_t)t->prom_rom_addr;
    return (uint8_t)((t->speech_rom[idx] >> (t->prom_bit & 7u)) & 1u);
}

static int read_bits(TMS5110A *t, int count) {
    int val = 0;
    for (int i = 0; i < count; i++) {
        val = (val << 1) | (int)read_bit_from_prom(t);
    }
    return val;
}

static void perform_dummy_read(TMS5110A *t) {
    if (t->schedule_dummy_read) {
        (void)read_bit_from_prom(t);
        t->schedule_dummy_read = 0u;
    }
}

static void chip_core_reset(TMS5110A *t) {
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

    /* Bagman uses the external TMSPROM interface: no dummy read after reset. */
    t->schedule_dummy_read = 0u;
    t->next_is_address = 0u;
    t->vsm_addr = 0u;
    t->addr_bit = 0u;
}

void tms5110_init(TMS5110A *t, const uint8_t *ctrl_prom, const uint8_t *speech_rom) {
    memset(t, 0, sizeof(*t));
    t->ctrl_prom = ctrl_prom;
    t->speech_rom = speech_rom;
    t->rom_mask = 0x0FFFu;
    chip_core_reset(t);
}

void tms5110_reset(TMS5110A *t) {
    const uint8_t *cp = t->ctrl_prom;
    const uint8_t *sr = t->speech_rom;
    uint16_t mask = t->rom_mask ? t->rom_mask : 0x0FFFu;
    memset(t, 0, sizeof(*t));
    t->ctrl_prom = cp;
    t->speech_rom = sr;
    t->rom_mask = mask;
    chip_core_reset(t);
}

void tms5110_ctl_w(TMS5110A *t, uint8_t data) {
    t->ctl_pins = (uint8_t)(data & 0x0Fu);
}

void tms5110_pdc_w(TMS5110A *t, int state) {
    uint8_t st = state ? 1u : 0u;
    if (t->pdc == st) {
        return;
    }
    t->pdc = st;
    if (st != 0u) {
        return; /* Commands latch on falling edge (1 -> 0) */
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

int tms5110_talk_status(const TMS5110A *t) {
    return (t->spen | t->talkd) ? 1 : 0;
}

static void parse_frame(TMS5110A *t) {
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

static int32_t lattice_filter(TMS5110A *t) {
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

int16_t tms5110_step_sample(TMS5110A *t) {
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
            t->excitation = (int8_t)k_chirp_table[ci];
        }

        /* Advance 13-bit LFSR 20 times per sample */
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

/* --- TMSPROM state machine (Bagman r6.bin) --- */

static void update_prom_cnt(TMS5110A *t) {
    if (!t->ctrl_prom) {
        return;
    }
    uint16_t prev_val = (uint16_t)t->ctrl_prom[t->prom_cnt & 0x1Fu] | 0x0200u;
    if (t->prom_enable && (prev_val & 0x0080u)) {
        t->prom_cnt |= 0x10u;
    } else {
        t->prom_cnt &= 0x0Fu;
    }
}

void tmsprom_tick(TMS5110A *t) {
    if (!t->ctrl_prom) {
        return;
    }
    update_prom_cnt(t);
    uint16_t ctrl = (uint16_t)t->ctrl_prom[t->prom_cnt & 0x1Fu] | 0x0200u;
    t->prom_cnt = (uint8_t)(((t->prom_cnt + 1u) & 0x0Fu) | (t->prom_cnt & 0x10u));

    if (ctrl & 0x0040u) {
        t->prom_rom_addr = 0u;
    }

    /* Bagman pin map: ctl1=0, ctl2=bit2, ctl4=0, ctl8=bit2, pdc=bit1 */
    uint8_t ctl = (ctrl & 0x0004u) ? 0x0Au : 0x00u;
    int pdc = (int)((ctrl >> 1) & 1u);
    tms5110_ctl_w(t, ctl);
    tms5110_pdc_w(t, pdc);
}

void tmsprom_bit_w(TMS5110A *t, uint8_t bit) {
    t->prom_bit = (uint8_t)(bit & 7u);
}

void tmsprom_enable_w(TMS5110A *t, int state) {
    uint8_t st = state ? 1u : 0u;
    if (st != t->prom_enable) {
        t->prom_enable = st;
        update_prom_cnt(t);
        if (st) {
            t->prom_cnt &= 0x10u;
        }
    }
}

void tmsprom_rom_csq_w(TMS5110A *t, int chip, int state) {
    if (!state) {
        t->prom_base_addr = chip ? 0x1000u : 0x0000u;
    }
}

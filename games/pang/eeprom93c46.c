#include "eeprom93c46.h"

#include <string.h>

enum {
    EE_WAIT_START = 0,
    EE_RECV_CMD   = 1,
    EE_SEND_DATA  = 2,
    EE_RECV_DATA  = 3,
    EE_RECV_WRAL  = 4,
    EE_DONE       = 5
};

void eeprom93c46_init(Eeprom93C46 *e) {
    memset(e, 0, sizeof(*e));
    for (int i = 0; i < EEPROM93C46_WORDS; i++) {
        e->data[i] = 0xFFFFu;
    }
    e->do_line = 1u; /* Idle / ready high */
    e->state   = EE_WAIT_START;
}

void eeprom93c46_cs_w(Eeprom93C46 *e, uint8_t state) {
    uint8_t next = state ? 1u : 0u;
    if (next == e->cs) {
        return;
    }
    e->cs = next;
    if (!next) {
        /* Falling edge of CS resets command FSM and sets DO ready high */
        e->state     = EE_WAIT_START;
        e->bits_left = 0u;
        e->shift_reg = 0u;
        e->do_line   = 1u;
    }
}

void eeprom93c46_di_w(Eeprom93C46 *e, uint8_t state) {
    e->di = state ? 1u : 0u;
}

uint8_t eeprom93c46_do_r(const Eeprom93C46 *e) {
    return e->do_line ? 1u : 0u;
}

void eeprom93c46_clk_w(Eeprom93C46 *e, uint8_t state) {
    uint8_t next = state ? 1u : 0u;
    uint8_t prev = e->clk;
    e->clk = next;

    /* Shift on rising edge of CLK while CS is asserted */
    if (!e->cs || !(next && !prev)) {
        return;
    }

    switch (e->state) {
        case EE_WAIT_START:
            if (e->di) {
                e->shift_reg = 0u;
                e->bits_left = 8u; /* 2-bit opcode + 6-bit address */
                e->state     = EE_RECV_CMD;
            }
            break;

        case EE_RECV_CMD:
            e->shift_reg = (uint16_t)((e->shift_reg << 1) | (e->di & 1u));
            e->bits_left--;
            if (e->bits_left == 0u) {
                uint8_t opcode = (uint8_t)((e->shift_reg >> 6) & 0x03u);
                uint8_t addr   = (uint8_t)(e->shift_reg & 0x3Fu);
                e->cur_addr = addr;

                switch (opcode) {
                    case 0x02u: /* READ */
                        e->shift_reg = e->data[addr];
                        e->bits_left = 16u;
                        e->do_line   = 0u; /* Leading dummy 0 bit */
                        e->state     = EE_SEND_DATA;
                        break;

                    case 0x01u: /* WRITE */
                        e->shift_reg = 0u;
                        e->bits_left = 16u;
                        e->state     = EE_RECV_DATA;
                        break;

                    case 0x03u: /* ERASE */
                        if (e->ewen) {
                            e->data[addr] = 0xFFFFu;
                        }
                        e->do_line = 1u;
                        e->state   = EE_DONE;
                        break;

                    case 0x00u: /* EWEN / EWDS / ERAL / WRAL */
                        switch ((addr >> 4) & 0x03u) {
                            case 0x03u: /* EWEN */
                                e->ewen = 1u;
                                e->state = EE_DONE;
                                break;
                            case 0x00u: /* EWDS */
                                e->ewen = 0u;
                                e->state = EE_DONE;
                                break;
                            case 0x02u: /* ERAL */
                                if (e->ewen) {
                                    for (int i = 0; i < EEPROM93C46_WORDS; i++) {
                                        e->data[i] = 0xFFFFu;
                                    }
                                }
                                e->do_line = 1u;
                                e->state   = EE_DONE;
                                break;
                            case 0x01u: /* WRAL */
                                e->shift_reg = 0u;
                                e->bits_left = 16u;
                                e->state     = EE_RECV_WRAL;
                                break;
                        }
                        break;
                }
            }
            break;

        case EE_SEND_DATA:
            e->do_line   = (uint8_t)((e->shift_reg >> 15) & 1u);
            e->shift_reg = (uint16_t)(e->shift_reg << 1);
            e->bits_left--;
            if (e->bits_left == 0u) {
                /* Auto-increment for sequential read if host keeps clocking */
                e->cur_addr  = (uint8_t)((e->cur_addr + 1u) & 0x3Fu);
                e->shift_reg = e->data[e->cur_addr];
                e->bits_left = 16u;
            }
            break;

        case EE_RECV_DATA:
            e->shift_reg = (uint16_t)((e->shift_reg << 1) | (e->di & 1u));
            e->bits_left--;
            if (e->bits_left == 0u) {
                if (e->ewen) {
                    e->data[e->cur_addr] = e->shift_reg;
                }
                e->do_line = 1u;
                e->state   = EE_DONE;
            }
            break;

        case EE_RECV_WRAL:
            e->shift_reg = (uint16_t)((e->shift_reg << 1) | (e->di & 1u));
            e->bits_left--;
            if (e->bits_left == 0u) {
                if (e->ewen) {
                    for (int i = 0; i < EEPROM93C46_WORDS; i++) {
                        e->data[i] = e->shift_reg;
                    }
                }
                e->do_line = 1u;
                e->state   = EE_DONE;
            }
            break;

        case EE_DONE:
        default:
            break;
    }
}

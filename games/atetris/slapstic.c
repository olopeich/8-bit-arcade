#include "slapstic.h"

#include <string.h>

static inline int slap_in_range(uint16_t addr) {
    return (addr & 0xE000u) == 0x6000u;
}

static inline int slap_is_reset(uint16_t addr) {
    return slap_in_range(addr) && ((addr & 0x1FFFu) == 0x0000u);
}

static inline void slap_change_bank(Slapstic101 *s, uint8_t bank) {
    bank &= 3u;
    if ((bank & 1u) != (s->current_bank & 1u)) {
        s->switches++;
    }
    s->current_bank = bank;
}

void slapstic101_reset(Slapstic101 *s) {
    memset(s, 0, sizeof(*s));
    s->state        = SLAP_IDLE;
    s->current_bank = 3u;
    s->loaded_bank  = 3u;
}

uint8_t slapstic101_bank(const Slapstic101 *s) {
    return (uint8_t)(s->current_bank & 1u);
}

void slapstic101_access(Slapstic101 *s, uint16_t addr) {
    int in_r     = slap_in_range(addr);
    uint16_t off = (uint16_t)(addr & 0x1FFFu);

    switch (s->state) {
        case SLAP_IDLE:
            if (slap_is_reset(addr)) {
                s->state = SLAP_ACTIVE;
            }
            break;

        case SLAP_ACTIVE:
            if (!in_r) break;
            if (off == 0x0080u) {
                slap_change_bank(s, 0u);
                s->state = SLAP_IDLE;
            } else if (off == 0x0090u) {
                slap_change_bank(s, 1u);
                s->state = SLAP_IDLE;
            } else if (off == 0x00A0u) {
                slap_change_bank(s, 2u);
                s->state = SLAP_IDLE;
            } else if (off == 0x00B0u) {
                slap_change_bank(s, 3u);
                s->state = SLAP_IDLE;
            } else if ((off & 0x1F00u) == 0x1E00u) {
                s->state = SLAP_ALT_VALID;
            } else if ((off & 0x1FF0u) == 0x1540u) {
                s->state = SLAP_BIT_LOAD;
            }
            break;

        case SLAP_ALT_VALID:
            if (slap_is_reset(addr)) {
                s->state = SLAP_ACTIVE;
            } else if (!in_r && off == 0x1FFFu) {
                s->state = SLAP_ALT_SELECT;
            } else {
                s->state = SLAP_ACTIVE;
            }
            break;

        case SLAP_ALT_SELECT:
            if (slap_is_reset(addr)) {
                s->state = SLAP_ACTIVE;
            } else if (in_r && (off & 0x1FFCu) == 0x1B5Cu) {
                s->loaded_bank = (uint8_t)(off & 3u);
                s->state       = SLAP_ALT_COMMIT;
            } else {
                s->state = SLAP_ACTIVE;
            }
            break;

        case SLAP_ALT_COMMIT:
            if (slap_is_reset(addr)) {
                s->state = SLAP_ACTIVE;
            } else if (in_r && (off & 0x1FCFu) == 0x0080u) {
                slap_change_bank(s, s->loaded_bank);
                s->state = SLAP_IDLE;
            }
            break;

        case SLAP_BIT_LOAD:
            if (slap_is_reset(addr)) {
                s->state = SLAP_ACTIVE;
            } else if (in_r && (off & 0x1FCFu) == 0x0080u) {
                s->loaded_bank = s->current_bank;
                s->state       = SLAP_BIT_SET_ODD;
            }
            break;

        case SLAP_BIT_SET_ODD:
            if (slap_is_reset(addr)) {
                s->state = SLAP_ACTIVE;
            } else if (!in_r) {
                break;
            } else if ((off & 0x1FF3u) == 0x1540u) {
                s->loaded_bank &= (uint8_t)~1u;
                s->state = SLAP_BIT_SET_EVEN;
            } else if ((off & 0x1FF3u) == 0x1541u) {
                s->loaded_bank |= 1u;
                s->state = SLAP_BIT_SET_EVEN;
            } else if ((off & 0x1FF3u) == 0x1542u) {
                s->loaded_bank &= (uint8_t)~2u;
                s->state = SLAP_BIT_SET_EVEN;
            } else if ((off & 0x1FF3u) == 0x1543u) {
                s->loaded_bank |= 2u;
                s->state = SLAP_BIT_SET_EVEN;
            } else if ((off & 0x1FF8u) == 0x1550u) {
                slap_change_bank(s, s->loaded_bank);
                s->state = SLAP_IDLE;
            }
            break;

        case SLAP_BIT_SET_EVEN:
            if (slap_is_reset(addr)) {
                s->state = SLAP_ACTIVE;
            } else if (!in_r) {
                break;
            } else if ((off & 0x1FF3u) == 0x1540u) {
                s->loaded_bank |= 2u;
                s->state = SLAP_BIT_SET_ODD;
            } else if ((off & 0x1FF3u) == 0x1541u) {
                s->loaded_bank &= (uint8_t)~2u;
                s->state = SLAP_BIT_SET_ODD;
            } else if ((off & 0x1FF3u) == 0x1542u) {
                s->loaded_bank |= 1u;
                s->state = SLAP_BIT_SET_ODD;
            } else if ((off & 0x1FF3u) == 0x1543u) {
                s->loaded_bank &= (uint8_t)~1u;
                s->state = SLAP_BIT_SET_ODD;
            } else if ((off & 0x1FF8u) == 0x1550u) {
                slap_change_bank(s, s->loaded_bank);
                s->state = SLAP_IDLE;
            }
            break;

        default:
            s->state = SLAP_IDLE;
            break;
    }
}

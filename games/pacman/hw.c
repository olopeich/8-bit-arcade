#include "hw.h"
#include "audio.h"

#include <string.h>

void pacman_hw_init(PacmanHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->sound_enable = 1u;
    hw->in0  = 0xFFu;
    hw->in1  = 0xFFu;
    hw->dsw1 = 0xC9u; /* 1C/1C (0x01), 3 lives (0x08), 10000 bonus (0x00), Normal (0x40), Normal names (0x80) */
    hw->dsw2 = 0xFFu; /* unused (active-high) */
}

void pacman_hw_attach(Z80CPU *cpu, PacmanHW *hw) {
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0x3FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x4000u, 0x47FFu, Z80_PAGE_RAM); /* videoram + colorram */
    z80_set_pages(cpu, 0x4C00u, 0x4FFFu, Z80_PAGE_RAM); /* work RAM + spriteram */

    cpu->hw_read    = pacman_hw_read;
    cpu->hw_write   = pacman_hw_write;
    cpu->port_read  = NULL;
    cpu->port_write = pacman_port_write;
    cpu->user       = hw;
}

uint8_t pacman_hw_read(Z80CPU *c, uint16_t addr) {
    PacmanHW *hw = (PacmanHW *)c->user;
    uint16_t a = addr & 0x7FFFu; /* Pac-Man PCB has no A15 */
    hw->mmio_reads++;

    if (a < 0x4000u) {
        return c->mem[a];
    }
    if ((a & 0x1000u) == 0u) {
        uint16_t ra = (uint16_t)(0x4000u | (a & 0x0FFFu));
        if (ra >= 0x4800u && ra < 0x4C00u) {
            return 0xBFu; /* pacman_read_nop (MAME pacman.cpp:1029) */
        }
        return c->mem[ra];
    }

    uint16_t off = a & 0x00FFu;
    if (off < 0x40u) return hw->in0;
    if (off < 0x80u) return hw->in1;
    if (off < 0xC0u) return hw->dsw1;
    return hw->dsw2;
}

void pacman_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    PacmanHW *hw = (PacmanHW *)c->user;
    uint16_t a = addr & 0x7FFFu; /* Pac-Man PCB has no A15 */
    hw->mmio_writes++;

    if (a < 0x4000u) {
        return;
    }
    if ((a & 0x1000u) == 0u) {
        uint16_t ra = (uint16_t)(0x4000u | (a & 0x0FFFu));
        if (ra >= 0x4800u && ra < 0x4C00u) {
            return; /* unmapped bus */
        }
        c->mem[ra] = val;
        return;
    }

    uint16_t off = a & 0x00FFu;
    if (off < 0x40u) {
        /* 74LS259 latch at 0x5000..0x5007 (mirror 0x38) */
        uint8_t bit = val & 1u;
        switch (off & 7u) {
            case 0:
                hw->irq_mask = bit;
                if (!bit) {
                    c->irq_pending = 0u;
                }
                break;
            case 1:
                hw->sound_enable = bit;
                if (hw->audio) {
                    pacman_audio_catchup(hw->audio, c->cycles);
                    namco_wsg_set_enable(&hw->audio->wsg, bit);
                }
                break;
            case 3:
                hw->flipscreen = bit;
                break;
            default:
                /* bits 2,4,5,6,7: unused / coin counter */
                break;
        }
        return;
    }
    if (off < 0x60u) {
        if (hw->audio) {
            pacman_audio_catchup(hw->audio, c->cycles);
            namco_wsg_write(&hw->audio->wsg, (uint8_t)(off & 0x1Fu), val);
        }
        return;
    }
    if (off < 0x70u) {
        hw->spriteram2[off & 0x0Fu] = val;
        return;
    }
    /* 0x70..0x7F nopw, 0x80..0xBF nopw, 0xC0..0xFF watchdog reset ignored */
}

void pacman_port_write(Z80CPU *c, uint16_t port, uint8_t val) {
    PacmanHW *hw = (PacmanHW *)c->user;
    if ((port & 0xFFu) == 0x00u) {
        hw->irq_vector = val;
        hw->port_writes++;
    }
}

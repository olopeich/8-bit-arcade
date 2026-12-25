#include "hw.h"
#include "audio.h"

#include <string.h>

void rallyx_hw_reset(RallyxHW *hw) {
    memset(&hw->state, 0, sizeof(hw->state));
    hw->p1_in = 0xFFu;
    hw->p2_in = 0xFFu; /* Upright, all buttons released */
    hw->dsw   = 0xCFu; /* 1C/1C, 3 Cars Easy, 20000 bonus, test off */
}

static uint8_t rallyx_hw_read(Z80CPU *c, uint16_t addr) {
    RallyxHW *hw = (RallyxHW *)c->user;
    if (!hw) {
        return 0xFFu;
    }
    switch (addr) {
        case 0xA000u: return hw->p1_in;
        case 0xA080u: return hw->p2_in;
        case 0xA100u: return hw->dsw;
        default:      return 0xFFu;
    }
}

static void rallyx_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    RallyxHW *hw = (RallyxHW *)c->user;
    if (!hw) {
        return;
    }
    if (addr >= 0xA000u && addr <= 0xA00Fu) {
        hw->state.radarattr[addr & 0x0Fu] = val;
        return;
    }
    if (addr == 0xA080u) {
        return; /* Watchdog reset */
    }
    if (addr >= 0xA100u && addr <= 0xA11Fu) {
        hw->state.wsg_writes++;
        if (hw->audio) {
            rallyx_audio_wsg_w(hw->audio, c->cycles, (uint8_t)(addr & 0x1Fu), val);
        }
        return;
    }
    if (addr == 0xA130u) {
        hw->state.scrollx = val;
        return;
    }
    if (addr == 0xA140u) {
        hw->state.scrolly = val;
        return;
    }
    if (addr == 0xA170u) {
        return; /* NOP */
    }
    if (addr >= 0xA180u && addr <= 0xA187u) {
        uint8_t bit = (uint8_t)(addr & 7u);
        uint8_t d   = (uint8_t)(val & 1u);
        switch (bit) {
            case 0:
                hw->state.bang_writes++;
                if (hw->audio) {
                    rallyx_audio_bang_w(hw->audio, c->cycles, d);
                }
                break;
            case 1:
                hw->state.irq_mask = d;
                if (!d) {
                    c->irq_pending = 0u;
                }
                break;
            case 2:
                hw->state.sound_on = d; /* Matches MAME rallyx.cpp:242-246 */
                break;
            case 3:
                hw->state.flip_screen = d;
                break;
            case 4:
                hw->state.led[0] = d;
                break;
            case 5:
                hw->state.led[1] = d;
                break;
            case 6:
                hw->state.coin_lockout = d;
                break;
            case 7:
                hw->state.coin_counter = d;
                break;
        }
    }
}

static void rallyx_port_write(Z80CPU *c, uint16_t port, uint8_t val) {
    RallyxHW *hw = (RallyxHW *)c->user;
    if (!hw) {
        return;
    }
    if ((port & 0xFFu) == 0x00u) {
        hw->state.irq_vector_byte = val;
    }
}

void rallyx_hw_attach(Z80CPU *cpu, RallyxHW *hw) {
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0x3FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x8000u, 0x8FFFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x9800u, 0x9FFFu, Z80_PAGE_RAM);

    cpu->user       = hw;
    cpu->hw_read    = rallyx_hw_read;
    cpu->hw_write   = rallyx_hw_write;
    cpu->port_read  = NULL;
    cpu->port_write = rallyx_port_write;
    cpu->ram_exec   = NULL;
}

void rallyx_hw_on_vblank(Z80CPU *cpu, RallyxHW *hw) {
    if (!hw->state.irq_mask) {
        return;
    }
    if (cpu->im == 2u) {
        uint16_t tbl = (uint16_t)(((uint16_t)cpu->i << 8) | (uint16_t)hw->state.irq_vector_byte);
        cpu->irq_vec = rt_r16(cpu, tbl);
    } else if (cpu->im == 0u) {
        if ((hw->state.irq_vector_byte & 0xC7u) == 0xC7u) {
            cpu->irq_vec = (uint16_t)(hw->state.irq_vector_byte & 0x38u);
        } else {
            cpu->irq_vec = 0x0038u;
        }
    } else {
        cpu->irq_vec = 0x0038u;
    }
    cpu->irq_pending = 1u;
    hw->state.irq_count++;
}

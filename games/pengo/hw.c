#include "hw.h"
#include "audio.h"

#include <string.h>

void pengo_hw_init(PengoHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->sound_enable = 1u;
    hw->in0  = 0xFFu;
    hw->in1  = 0xFFu;
    hw->dsw1 = 0xB0u; /* 30000 bonus, demo sound ON, upright, 3 lives, rack test OFF, Medium */
    hw->dsw2 = 0xCCu; /* 1C_1C both coin slots */
}

void pengo_hw_attach(Z80CPU *cpu, PengoHW *hw) {
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0x7FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x8000u, 0x8FFFu, Z80_PAGE_RAM);

    cpu->hw_read = pengo_hw_read;
    cpu->hw_write = pengo_hw_write;
    cpu->port_read = NULL;
    cpu->port_write = NULL;
    cpu->user = hw;
}

uint8_t pengo_hw_read(Z80CPU *c, uint16_t addr) {
    PengoHW *hw = (PengoHW *)c->user;
    hw->mmio_reads++;

    if (addr >= 0x9000u && addr <= 0x903Fu) return hw->dsw2;
    if (addr >= 0x9040u && addr <= 0x907Fu) return hw->dsw1;
    if (addr >= 0x9080u && addr <= 0x90BFu) return hw->in1;
    if (addr >= 0x90C0u && addr <= 0x90FFu) return hw->in0;
    return 0xFFu;
}

void pengo_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    PengoHW *hw = (PengoHW *)c->user;
    hw->mmio_writes++;

    if (addr >= 0x9000u && addr <= 0x901Fu) {
        if (hw->audio) {
            pengo_audio_catchup(hw->audio, c->cycles);
            namco_wsg_write(&hw->audio->wsg, (uint8_t)(addr & 0x1Fu), val);
        }
        return;
    }

    if (addr >= 0x9020u && addr <= 0x902Fu) {
        hw->spriteram2[addr & 0x0Fu] = val;
        return;
    }

    if (addr >= 0x9040u && addr <= 0x9047u) {
        uint8_t bit = val & 1u;
        switch (addr & 7u) {
            case 0:
                hw->irq_mask = bit;
                if (!bit) {
                    c->irq_pending = 0u;
                }
                break;
            case 1:
                hw->sound_enable = bit;
                if (hw->audio) {
                    pengo_audio_catchup(hw->audio, c->cycles);
                    namco_wsg_set_enable(&hw->audio->wsg, bit);
                }
                break;
            case 2: hw->palette_bank = bit; break;
            case 3: hw->flipscreen = bit; break;
            case 4: break; /* coin counter 0 */
            case 5: break; /* coin counter 1 */
            case 6: hw->colortable_bank = bit; break;
            case 7: hw->gfx_bank = bit; break;
        }
        return;
    }

    /* 0x9070 watchdog reset ignored */
}

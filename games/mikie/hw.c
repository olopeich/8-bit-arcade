#include "hw.h"
#include "audio.h"

#include <string.h>

void mikie_hw_reset(MikieHW *hw) {
    memset(&hw->state, 0, sizeof(hw->state));
    hw->system_in = 0xFFu;
    hw->p1_in     = 0xFFu;
    hw->p2_in     = 0xFFu;
    hw->dsw1      = 0xFFu; /* 1C/1C Coin A & B */
    hw->dsw2      = 0x7Bu; /* 3 lives, Upright, 20k/70k/50k+, Easy, Demo Sounds ON */
    hw->dsw3      = 0xFEu; /* Flip OFF, Upright Single */
}

uint8_t mikie_hw_read(M6809CPU *c, uint16_t addr) {
    MikieHW *hw = (MikieHW *)c->hw_ctx;
    switch (addr) {
        case 0x2400u: return hw->system_in;
        case 0x2401u: return hw->p1_in;
        case 0x2402u: return hw->p2_in;
        case 0x2403u: return hw->dsw3;
        case 0x2500u: return hw->dsw1;
        case 0x2501u: return hw->dsw2;
        default:      return 0xFFu;
    }
}

void mikie_hw_write(M6809CPU *c, uint16_t addr, uint8_t val) {
    MikieHW *hw = (MikieHW *)c->hw_ctx;

    /* 74LS259 mainlatch (0x2000..0x2007), MAME mikie.cpp:308, 460-467 */
    if (addr >= 0x2000u && addr <= 0x2007u) {
        uint8_t bit = (uint8_t)(addr & 7u);
        uint8_t d   = (uint8_t)(val & 1u);
        switch (bit) {
            case 0:
                hw->state.coin_counter[0] = d;
                break;
            case 1:
                hw->state.coin_counter[1] = d;
                break;
            case 2:
                if (!hw->state.sound_irq_latch && d) {
                    hw->state.sound_irq_count++;
                    if (hw->audio) {
                        mikie_audio_irq_trigger(hw->audio, c->cycles);
                    }
                }
                hw->state.sound_irq_latch = d;
                break;
            case 6:
                hw->state.flip_screen = d;
                break;
            case 7:
                hw->state.irq_mask = d;
                if (!d) {
                    m6809_set_irq(c, 0);
                }
                break;
            default:
                break;
        }
        return;
    }
    if (addr == 0x2200u) {
        hw->state.palettebank = (uint8_t)(val & 0x07u);
        return;
    }
    if (addr == 0x2400u) {
        hw->state.sound_cmd_count++;
        if (hw->audio) {
            mikie_audio_latch_w(hw->audio, c->cycles, val);
        }
        return;
    }
    /* 0x2100: watchdog reset; 0x2300: unused NOP */
}

void mikie_hw_attach(M6809CPU *cpu, MikieHW *hw) {
    cpu->bank_start = 0u;
    cpu->bank_end   = 0u;
    cpu->rom_bank   = 0u;
    cpu->hw_read    = mikie_hw_read;
    cpu->hw_write   = mikie_hw_write;
    cpu->ram_exec   = NULL;
    cpu->hw_ctx     = hw;

    /* MAME mikie.cpp:305-324 main_map */
    m6809_map_pages(cpu, 0x00u, 0x00u, M6809_PAGE_RAM, M6809_PAGE_RAM);
    m6809_map_pages(cpu, 0x01u, 0x27u, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(cpu, 0x28u, 0x3Fu, M6809_PAGE_RAM, M6809_PAGE_RAM);
    m6809_map_pages(cpu, 0x40u, 0xFFu, M6809_PAGE_ROM, M6809_PAGE_ROM);
}

void mikie_hw_on_vblank(M6809CPU *cpu, MikieHW *hw) {
    if (hw->state.irq_mask) {
        m6809_set_irq(cpu, 1);
        hw->state.irq_count++;
    }
}

#include "hw.h"

#include <string.h>

void vigilant_hw_init(VigilantHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->rear_disable = 1u; /* MAME video_reset(): vigilant.cpp:208 */
    hw->in0  = 0xFFu;
    hw->in1  = 0xFFu;
    hw->in2  = 0xFFu;
    hw->dsw1 = 0xFFu;
    hw->dsw2 = 0xFDu;
}

static uint8_t vigilant_hw_read(Z80CPU *c, uint16_t addr) {
    VigilantHW *hw = (VigilantHW *)c->user;
    if (addr >= 0x8000u && addr < 0xC000u) {
        if (hw->rom_bank < 4u && hw->maindata) {
            return hw->maindata[((uint32_t)hw->rom_bank << 14) | (addr & 0x3FFFu)];
        }
        return 0x00u; /* banks 4..7 unpopulated in MAME (0x20000..0x2FFFF) */
    }
    return 0xFFu;
}

static uint8_t vigilant_port_read(Z80CPU *c, uint16_t port) {
    VigilantHW *hw = (VigilantHW *)c->user;
    switch (port & 0xFFu) {
        case 0x00u: return hw->in0;
        case 0x01u: return hw->in1;
        case 0x02u: return hw->in2;
        case 0x03u: return hw->dsw1;
        case 0x04u: return hw->dsw2;
        default:    return 0xFFu;
    }
}

static void vigilant_port_write(Z80CPU *c, uint16_t port, uint8_t val) {
    VigilantHW *hw = (VigilantHW *)c->user;
    switch (port & 0xFFu) {
        case 0x00u:
            if (hw->audio) {
                vigilant_audio_cmd_w(hw->audio, c->cycles, val);
            }
            hw->snd_cmds++;
            break;
        case 0x01u:
            hw->out2 = val;
            break;
        case 0x04u:
            hw->rom_bank = (uint8_t)(val & 0x07u);
            hw->bank_switches++;
            break;
        case 0x80u:
            hw->horiz_scroll_low = val;
            break;
        case 0x81u:
            hw->horiz_scroll_high = (uint16_t)val * 256u;
            break;
        case 0x82u:
            hw->rear_horiz_scroll_low = val;
            break;
        case 0x83u:
            hw->rear_horiz_scroll_high = (uint16_t)(val & 0x07u) * 256u;
            break;
        case 0x84u:
            hw->rear_disable = (val & 0x40u) ? 1u : 0u;
            hw->rear_color   = (uint8_t)(val & 0x0Du);
            break;
        default:
            break;
    }
}

void vigilant_hw_attach(Z80CPU *cpu, VigilantHW *hw) {
    /* Memory map (vigilant.cpp:742-750) */
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0x7FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x8000u, 0xBFFFu, Z80_PAGE_HW);  /* banked data ROM */
    z80_set_pages(cpu, 0xC000u, 0xC0FFu, Z80_PAGE_RAM); /* spriteram (0xC020..0xC0DF) */
    z80_set_pages(cpu, 0xC800u, 0xCFFFu, Z80_PAGE_RAM); /* paletteram */
    z80_set_pages(cpu, 0xD000u, 0xDFFFu, Z80_PAGE_RAM); /* videoram */
    z80_set_pages(cpu, 0xE000u, 0xEFFFu, Z80_PAGE_RAM); /* work RAM */

    cpu->hw_read    = vigilant_hw_read;
    cpu->hw_write   = NULL;
    cpu->port_read  = vigilant_port_read;
    cpu->port_write = vigilant_port_write;
    cpu->ram_exec   = NULL;
    cpu->user       = hw;
    cpu->bank_start = 0u;
    cpu->bank_end   = 0u;
}

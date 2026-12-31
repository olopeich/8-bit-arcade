#include "hw.h"

#include <string.h>

static uint8_t ldrun_read_hw(Z80CPU *cpu, uint16_t addr) {
    (void)cpu;
    (void)addr;
    return 0xFFu;
}

static void ldrun_write_hw(Z80CPU *cpu, uint16_t addr, uint8_t val) {
    LdrunHW *hw = (LdrunHW *)cpu->user;
    if (!hw) return;

    if (addr >= 0xC000u && addr <= 0xC0FFu) {
        hw->spriteram[addr - 0xC000u] = val;
        return;
    }
}

static uint8_t ldrun_port_read(Z80CPU *cpu, uint16_t port) {
    const LdrunHW *hw = (const LdrunHW *)cpu->user;
    if (!hw) return 0xFFu;

    switch (port & 0xFFu) {
        case 0x00u: return hw->sys;
        case 0x01u: return hw->p1;
        case 0x02u: return hw->p2;
        case 0x03u: return hw->dsw1;
        case 0x04u: return hw->dsw2;
        default:    return 0xFFu;
    }
}

static void ldrun_port_write(Z80CPU *cpu, uint16_t port, uint8_t val) {
    LdrunHW *hw = (LdrunHW *)cpu->user;
    if (!hw) return;

    switch (port & 0xFFu) {
        case 0x00u:
            hw->snd_cmds++;
            if (hw->audio) {
                ldrun_audio_cmd_w(hw->audio, cpu->cycles, val);
            }
            break;
        case 0x01u:
            /* MAME m62_v.cpp:227-232 */
            hw->flipscreen = (uint8_t)((val ^ ((~hw->dsw2) & 1u)) & 1u);
            break;
        default:
            break;
    }
}

void ldrun_hw_init(LdrunHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->sys  = 0xFFu;
    hw->p1   = 0xFFu;
    hw->p2   = 0xFFu;
    hw->dsw1 = 0xFFu; /* Timer Slow, 3 lives, 1C_1C */
    hw->dsw2 = 0xFDu; /* Flip Off, Upright, Coin Mode 1, Cheats Off, Service Off */
}

void ldrun_hw_attach(Z80CPU *cpu, LdrunHW *hw) {
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0x7FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0xD000u, 0xEFFFu, Z80_PAGE_RAM); /* tileram D000-DFFF, work RAM E000-EFFF */

    cpu->user       = hw;
    cpu->hw_read    = ldrun_read_hw;
    cpu->hw_write   = ldrun_write_hw;
    cpu->port_read  = ldrun_port_read;
    cpu->port_write = ldrun_port_write;
    cpu->ram_exec   = NULL;
}

#include "hw.h"
#include "audio.h"

#include <string.h>

static uint8_t panic_hw_read(Z80CPU *c, uint16_t addr) {
    PanicHW *hw = (PanicHW *)c->user;
    if (!hw) return 0xFFu;

    switch (addr) {
        case 0x6800u: return hw->p1;
        case 0x6801u: return hw->p2;
        case 0x6802u: return hw->dsw;
        case 0x6803u: return hw->system;
        default:      return 0xFFu;
    }
}

static void panic_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    PanicHW *hw = (PanicHW *)c->user;
    if (!hw) return;

    if (addr >= 0x6000u && addr <= 0x601Fu) {
        hw->spriteram[addr & 0x1Fu] = val;
        return;
    }
    if (addr >= 0x7000u && addr <= 0x700Bu) {
        if (hw->audio) {
            panic_audio_write(hw->audio, c->cycles, (uint8_t)(addr - 0x7000u), val);
        }
        return;
    }
    if (addr >= 0x700Cu && addr <= 0x700Eu) {
        hw->color_regs[addr - 0x700Cu] = val ? 1u : 0u;
        return;
    }
    if (addr == 0x700Fu) {
        hw->flip_screen = (val != 0u) ? 1u : 0u;
        return;
    }
    if (addr == 0x7800u || addr == 0x7801u) {
        if (hw->audio) {
            panic_audio_write2(hw->audio, c->cycles, (uint8_t)(addr - 0x7800u), val);
        }
        return;
    }
}

void panic_hw_init(PanicHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->p1     = 0xFFu;
    hw->p2     = 0xFFu;
    hw->dsw    = 0x40u; /* Coin A 1C/1C, Upright, Bonus 3000, 3 Lives, Coin B 1C/1C */
    hw->system = 0xFFu;
}

void panic_hw_attach(Z80CPU *cpu, PanicHW *hw) {
    cpu->user       = hw;
    cpu->hw_read    = panic_hw_read;
    cpu->hw_write   = panic_hw_write;
    cpu->port_read  = NULL;
    cpu->port_write = NULL;
    cpu->ram_exec   = NULL;
    cpu->bank_start = 0u;
    cpu->bank_end   = 0u;
    cpu->rom_bank   = 0u;

    /* 0x0000..0x3FFF: 14 KB ROM (0x3800..0x3FFF zeroed)
     * 0x4000..0x5FFF: 8 KB 1-bpp bitmap VRAM + work RAM + stack + RTOS TCBs
     * 0x6000..0xFFFF: Memory-mapped I/O & sprite RAM
     */
    z80_set_pages(cpu, 0x0000u, 0x3FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x4000u, 0x5FFFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x6000u, 0xFFFFu, Z80_PAGE_HW);
}

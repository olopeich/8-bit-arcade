#include "hw.h"
#include "audio.h"

#include <string.h>

/* Clean-room Galaxian (Namco 1979) memory map matching MAME galaxian.cpp:1742-1777. */

static uint8_t galaxian_hw_read(Z80CPU *c, uint16_t addr) {
    GalaxianHW *hw = (GalaxianHW *)c->user;

    if (addr < 0x2800u) return c->mem[addr];
    if (addr >= 0x4000u && addr < 0x4800u) return c->mem[0x4000u | (addr & 0x03FFu)];
    if (addr >= 0x5000u && addr < 0x5800u) return c->mem[0x5000u | (addr & 0x03FFu)];
    if (addr >= 0x5800u && addr < 0x6000u) return c->mem[0x5800u | (addr & 0x00FFu)];

    if (addr >= 0x6000u && addr < 0x6800u) return hw->in0;
    if (addr >= 0x6800u && addr < 0x7000u) return hw->in1;
    if (addr >= 0x7000u && addr < 0x7800u) return hw->in2;
    /* 0x7800..0x7FFF: watchdog reset read */
    return 0xFFu;
}

static void galaxian_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    GalaxianHW *hw = (GalaxianHW *)c->user;
    hw->mmio_writes++;

    if (addr >= 0x4000u && addr < 0x4800u) {
        c->mem[0x4000u | (addr & 0x03FFu)] = val;
        return;
    }
    if (addr >= 0x5000u && addr < 0x5800u) {
        c->mem[0x5000u | (addr & 0x03FFu)] = val;
        return;
    }
    if (addr >= 0x5800u && addr < 0x6000u) {
        c->mem[0x5800u | (addr & 0x00FFu)] = val;
        return;
    }
    if (addr >= 0x6000u && addr < 0x6800u) {
        uint8_t off = (uint8_t)(addr & 7u);
        if (off >= 4u && hw->audio) {
            galaxian_audio_lfo_freq_w(hw->audio, c->cycles, (uint8_t)(off - 4u), val & 1u);
        }
        return;
    }
    if (addr >= 0x6800u && addr < 0x7000u) {
        if (hw->audio) {
            galaxian_audio_sound_w(hw->audio, c->cycles, (uint8_t)(addr & 7u), val & 1u);
        }
        return;
    }
    if (addr >= 0x7000u && addr < 0x7800u) {
        uint8_t off = (uint8_t)(addr & 7u);
        uint8_t bit = val & 1u;
        switch (off) {
            case 1:
                hw->nmi_enable = bit;
                if (!bit) {
                    c->nmi_pending = 0u;
                }
                break;
            case 4:
                hw->stars_enable = bit;
                break;
            case 6:
                hw->flip_x = bit;
                break;
            case 7:
                hw->flip_y = bit;
                break;
            default:
                break;
        }
        return;
    }
    if (addr >= 0x7800u && addr < 0x8000u) {
        if (hw->audio) {
            galaxian_audio_pitch_w(hw->audio, c->cycles, val);
        }
    }
}

void galaxian_hw_init(GalaxianHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->dsw_in2 = 0x04u; /* 3 lives, 7000 bonus, 1C/1C, Upright */
    hw->in2     = 0x04u;
}

void galaxian_hw_attach(Z80CPU *cpu, GalaxianHW *hw) {
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0x27FFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x4000u, 0x43FFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x5000u, 0x53FFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x5800u, 0x58FFu, Z80_PAGE_RAM);

    cpu->hw_read    = galaxian_hw_read;
    cpu->hw_write   = galaxian_hw_write;
    cpu->port_read  = NULL;
    cpu->port_write = NULL;
    cpu->user       = hw;
}

#include "hw.h"
#include "audio.h"

#include <string.h>

/* Clean-room Moon Cresta (Nichibutsu 1980) memory map & ROM decryption (BSD-3-Clause).
 * Reference specification: MAME src/mame/galaxian/galaxian.cpp (mooncrst_map, decode_mooncrst).
 */

void mooncrst_decrypt_rom(uint8_t *buf, size_t len) {
    for (size_t offs = 0; offs < len; offs++) {
        uint8_t data = buf[offs];
        uint8_t res  = data;
        if (data & 0x02u) res ^= 0x40u;
        if (data & 0x20u) res ^= 0x04u;
        if ((offs & 1u) == 0u) {
            uint8_t b6 = (uint8_t)((res >> 6) & 1u);
            uint8_t b2 = (uint8_t)((res >> 2) & 1u);
            res = (uint8_t)((res & ~0x44u) | (b2 << 6) | (b6 << 2));
        }
        buf[offs] = res;
    }
}

static uint8_t mooncrst_hw_read(Z80CPU *c, uint16_t addr) {
    MooncrstHW *hw = (MooncrstHW *)c->user;

    if (addr < 0x4000u) return c->mem[addr];
    if (addr >= 0x8000u && addr < 0x8800u) return c->mem[0x8000u | (addr & 0x03FFu)];
    if (addr >= 0x9000u && addr < 0x9800u) return c->mem[0x9000u | (addr & 0x03FFu)];
    if (addr >= 0x9800u && addr < 0xA000u) return c->mem[0x9800u | (addr & 0x00FFu)];

    if (addr >= 0xA000u && addr < 0xA800u) return hw->in0;
    if (addr >= 0xA800u && addr < 0xB000u) return hw->in1;
    if (addr >= 0xB000u && addr < 0xB800u) return hw->in2;
    /* 0xB800..0xBFFF: watchdog reset read */
    return 0xFFu;
}

static void mooncrst_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    MooncrstHW *hw = (MooncrstHW *)c->user;
    hw->mmio_writes++;

    if (addr >= 0x8000u && addr < 0x8800u) {
        c->mem[0x8000u | (addr & 0x03FFu)] = val;
        return;
    }
    if (addr >= 0x9000u && addr < 0x9800u) {
        c->mem[0x9000u | (addr & 0x03FFu)] = val;
        return;
    }
    if (addr >= 0x9800u && addr < 0xA000u) {
        c->mem[0x9800u | (addr & 0x00FFu)] = val;
        return;
    }
    if (addr >= 0xA000u && addr < 0xA800u) {
        uint8_t off = (uint8_t)(addr & 7u);
        if (off < 3u) {
            hw->gfxbank[off] = val & 1u;
        } else if (off >= 4u && hw->audio) {
            mooncrst_audio_lfo_freq_w(hw->audio, c->cycles, (uint8_t)(off - 4u), val & 1u);
        }
        /* off == 3: coin counter (no-op) */
        return;
    }
    if (addr >= 0xA800u && addr < 0xB000u) {
        if (hw->audio) {
            mooncrst_audio_sound_w(hw->audio, c->cycles, (uint8_t)(addr & 7u), val & 1u);
        }
        return;
    }
    if (addr >= 0xB000u && addr < 0xB800u) {
        uint8_t off = (uint8_t)(addr & 7u);
        uint8_t bit = val & 1u;
        switch (off) {
            case 0:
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
    if (addr >= 0xB800u && addr < 0xC000u) {
        if (hw->audio) {
            mooncrst_audio_pitch_w(hw->audio, c->cycles, val);
        }
    }
}

void mooncrst_hw_init(MooncrstHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->dsw_in0 = 0x00u; /* Upright */
    hw->dsw_in1 = 0x80u; /* Bonus 30000, English */
    hw->dsw_in2 = 0x00u; /* Coin A 1C/1C, Coin B 1C/1C */
    hw->in1     = 0x80u;
}

void mooncrst_hw_attach(Z80CPU *cpu, MooncrstHW *hw) {
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0x3FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x8000u, 0x83FFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x9000u, 0x93FFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x9800u, 0x98FFu, Z80_PAGE_RAM);

    cpu->hw_read    = mooncrst_hw_read;
    cpu->hw_write   = mooncrst_hw_write;
    cpu->port_read  = NULL;
    cpu->port_write = NULL;
    cpu->user       = hw;
}

#include "hw.h"

#include <string.h>

void scramble_hw_init(ScrambleHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->in0       = 0xFFu;
    hw->dsw_lives = 0x00u; /* 3 lives */
    hw->in1       = 0xFCu;
    hw->dsw_in2   = 0x00u; /* 1C/1C, Upright */
    hw->in2       = 0xF1u;
}

static void theend_protection_w(ScrambleHW *hw, uint8_t val) {
    hw->prot_state = (uint16_t)((hw->prot_state << 4) | (val & 0x0Fu));
    uint8_t num1 = (uint8_t)((hw->prot_state >> 8) & 0x0Fu);
    uint8_t num2 = (uint8_t)((hw->prot_state >> 4) & 0x0Fu);
    uint8_t op   = (uint8_t)(hw->prot_state & 0x0Fu);
    switch (op) {
        case 0x6u: hw->prot_result ^= 0x80u; break;
        case 0x9u: hw->prot_result = (uint8_t)(((num1 + 1u) > 0x0Fu ? 0x0Fu : (num1 + 1u)) << 4); break;
        case 0xBu: hw->prot_result = (uint8_t)((num2 > num1 ? (unsigned)(num2 - num1) : 0u) << 4); break;
        case 0xAu: hw->prot_result = 0x00u; break;
        default: break;
    }
}

static uint8_t in2_with_prot(const ScrambleHW *hw) {
    /* Bits 5 (0x20) and 7 (0x80) are IP_ACTIVE_LOW driven by (prot_result >> 7) & 1 */
    uint8_t v = (uint8_t)(hw->in2 | 0xA0u);
    if (hw->prot_result & 0x80u) {
        v &= (uint8_t)~0xA0u;
    }
    return v;
}

static uint8_t scramble_hw_read(Z80CPU *c, uint16_t addr) {
    ScrambleHW *hw = (ScrambleHW *)c->user;

    if (addr >= 0x4000u && addr < 0x4800u) return c->mem[addr];
    if (addr >= 0x4800u && addr < 0x5000u) return c->mem[0x4800u | (addr & 0x03FFu)];
    if (addr >= 0x5000u && addr < 0x5800u) return c->mem[0x5000u | (addr & 0x00FFu)];
    if (addr >= 0x7000u && addr < 0x7800u) return 0xFFu; /* watchdog reset */

    if (addr >= 0x8000u) {
        uint16_t off = (uint16_t)(addr - 0x8000u);
        uint16_t reg = off & 3u;
        uint8_t res = 0xFFu;
        if (off & 0x0100u) {
            switch (reg) {
                case 0: res &= hw->in0; break;
                case 1: res &= hw->in1; break;
                case 2: res &= in2_with_prot(hw); break;
                case 3: res &= hw->ppi0_ctrl; break;
            }
        }
        if (off & 0x0200u) {
            switch (reg) {
                case 0: res &= hw->ppi1_pa; break;
                case 1: res &= hw->ppi1_pb; break;
                case 2: res &= hw->prot_result; break;
                case 3: res &= hw->ppi1_ctrl; break;
            }
        }
        return res;
    }
    return 0xFFu;
}

static void scramble_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    ScrambleHW *hw = (ScrambleHW *)c->user;

    if (addr >= 0x4000u && addr < 0x4800u) { c->mem[addr] = val; return; }
    if (addr >= 0x4800u && addr < 0x5000u) { c->mem[0x4800u | (addr & 0x03FFu)] = val; return; }
    if (addr >= 0x5000u && addr < 0x5800u) { c->mem[0x5000u | (addr & 0x00FFu)] = val; return; }

    if (addr >= 0x6800u && addr < 0x7000u) {
        uint8_t bit = val & 1u;
        switch (addr & 7u) {
            case 1:
                hw->irq_enable = bit;
                if (!bit) c->nmi_pending = 0u;
                break;
            case 2: break; /* coin counter */
            case 3: hw->bg_enable = bit; break;
            case 4: hw->stars_enable = bit; break;
            case 6: hw->flip_x = bit; break;
            case 7: hw->flip_y = bit; break;
            default: break;
        }
        return;
    }

    if (addr >= 0x8000u) {
        uint16_t off = (uint16_t)(addr - 0x8000u);
        uint16_t reg = off & 3u;
        if (off & 0x0100u) {
            if (reg == 3u) {
                hw->ppi0_ctrl = val;
            }
        }
        if (off & 0x0200u) {
            switch (reg) {
                case 0:
                    hw->ppi1_pa = val;
                    if (hw->audio) {
                        scramble_audio_set_latch(hw->audio, c->cycles, val);
                    }
                    hw->snd_cmds++;
                    break;
                case 1:
                    hw->ppi1_pb = val;
                    if (hw->audio) {
                        scramble_audio_control_w(hw->audio, c->cycles, val);
                    }
                    break;
                case 2:
                    theend_protection_w(hw, val);
                    break;
                case 3:
                    hw->ppi1_ctrl = val;
                    break;
            }
        }
        return;
    }
}

void scramble_hw_attach(Z80CPU *cpu, ScrambleHW *hw) {
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0x3FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x4000u, 0x47FFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x4800u, 0x4BFFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x5000u, 0x50FFu, Z80_PAGE_RAM);

    cpu->hw_read    = scramble_hw_read;
    cpu->hw_write   = scramble_hw_write;
    cpu->port_read  = NULL;
    cpu->port_write = NULL;
    cpu->ram_exec   = NULL;
    cpu->user       = hw;
    cpu->bank_start = 0u;
    cpu->bank_end   = 0u;
}

#include "hw.h"

#include <string.h>

void frogger_hw_init(FroggerHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->in0       = 0xFFu;
    hw->dsw_lives = 0x00u; /* 3 lives */
    hw->in1       = 0xFCu;
    hw->dsw_in2   = 0x00u; /* 1C/1C, Upright */
    hw->in2       = 0xF1u;
    hw->in3       = 0xFFu;
}

static uint8_t frogger_hw_read(Z80CPU *c, uint16_t addr) {
    FroggerHW *hw = (FroggerHW *)c->user;

    if (addr >= 0x8000u && addr < 0x8800u) return c->mem[addr];
    if (addr >= 0x8800u && addr < 0x9000u) return 0xFFu; /* watchdog reset */
    if (addr >= 0xA800u && addr < 0xB000u) return c->mem[0xA800u | (addr & 0x03FFu)];
    if (addr >= 0xB000u && addr < 0xB800u) return c->mem[0xB000u | (addr & 0x00FFu)];

    if (addr >= 0xC000u) {
        uint16_t off = (uint16_t)(addr - 0xC000u);
        uint16_t reg = (off >> 1) & 3u;
        uint8_t res = 0xFFu;
        if (off & 0x2000u) {
            switch (reg) {
                case 0: res &= hw->in0; break;
                case 1: res &= hw->in1; break;
                case 2: res &= hw->in2; break;
                case 3: res &= hw->ppi0_ctrl; break;
            }
        }
        if (off & 0x1000u) {
            switch (reg) {
                case 0: res &= hw->ppi1_pa; break;
                case 1: res &= hw->ppi1_pb; break;
                case 2: res &= hw->in3; break;
                case 3: res &= hw->ppi1_ctrl; break;
            }
        }
        return res;
    }
    return 0xFFu;
}

static void frogger_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    FroggerHW *hw = (FroggerHW *)c->user;

    if (addr >= 0x8000u && addr < 0x8800u) { c->mem[addr] = val; return; }
    if (addr >= 0xA800u && addr < 0xB000u) { c->mem[0xA800u | (addr & 0x03FFu)] = val; return; }
    if (addr >= 0xB000u && addr < 0xB800u) { c->mem[0xB000u | (addr & 0x00FFu)] = val; return; }

    if (addr >= 0xB800u && addr < 0xC000u) {
        uint8_t bit = val & 1u;
        switch (addr & 0x001Cu) {
            case 0x08u:
                hw->irq_enable = bit;
                if (!bit) c->nmi_pending = 0u;
                break;
            case 0x0Cu: hw->flip_y = bit; break;
            case 0x10u: hw->flip_x = bit; break;
            default: break; /* 0x18/0x1C coin counters */
        }
        return;
    }

    if (addr >= 0xC000u) {
        uint16_t off = (uint16_t)(addr - 0xC000u);
        uint16_t reg = (off >> 1) & 3u;
        if (off & 0x2000u) {
            if (reg == 3u) {
                hw->ppi0_ctrl = val;
            }
        }
        if (off & 0x1000u) {
            switch (reg) {
                case 0:
                    hw->ppi1_pa = val;
                    if (hw->audio) {
                        frogger_audio_set_latch(hw->audio, c->cycles, val);
                    }
                    hw->snd_cmds++;
                    break;
                case 1:
                    hw->ppi1_pb = val;
                    if (hw->audio) {
                        frogger_audio_control_w(hw->audio, c->cycles, val);
                    }
                    break;
                case 3:
                    hw->ppi1_ctrl = val;
                    break;
                default:
                    break;
            }
        }
        return;
    }
}

void frogger_hw_attach(Z80CPU *cpu, FroggerHW *hw) {
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0x3FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x8000u, 0x87FFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0xA800u, 0xABFFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0xB000u, 0xB0FFu, Z80_PAGE_RAM);

    cpu->hw_read    = frogger_hw_read;
    cpu->hw_write   = frogger_hw_write;
    cpu->port_read  = NULL;
    cpu->port_write = NULL;
    cpu->ram_exec   = NULL;
    cpu->user       = hw;
    cpu->bank_start = 0u;
    cpu->bank_end   = 0u;
}

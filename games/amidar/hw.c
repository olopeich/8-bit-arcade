#include "hw.h"

#include <string.h>

void amidar_hw_init(AmidarHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->in0       = 0xFFu;
    hw->dsw_lives = 0x03u; /* 3 lives */
    hw->in1       = 0xFFu;
    hw->dsw_in2   = 0x00u; /* Demo Sounds On, Bonus 30k/50k, Upright */
    hw->in2       = 0xF1u; /* Up/Down released (bits 4,6 = 1), unused 5,7=1, bit 0=1 */
    hw->dsw_in3   = 0xFFu; /* Coin A/B 1C/1C */
    hw->in3       = 0xFFu;
}

static uint8_t amidar_hw_read(Z80CPU *c, uint16_t addr) {
    AmidarHW *hw = (AmidarHW *)c->user;
    uint16_t a = addr & 0xBFFFu; /* mirror 0x4000 */

    if (a >= 0x8000u && a < 0x8800u) return c->mem[a];
    if (a >= 0x9000u && a < 0x9800u) return c->mem[0x9000u | (a & 0x03FFu)];
    if (a >= 0x9800u && a < 0xA000u) return c->mem[0x9800u | (a & 0x00FFu)];

    if (a >= 0xA800u && a < 0xB000u) {
        return 0xFFu; /* watchdog reset */
    }
    if (a >= 0xB000u && a < 0xB800u) {
        switch ((a >> 4) & 3u) {
            case 0: return hw->in0;
            case 1: return hw->in1;
            case 2: return hw->in2;
            case 3: return hw->ppi0_ctrl;
        }
    }
    if (a >= 0xB800u && a < 0xC000u) {
        switch ((a >> 4) & 3u) {
            case 0: return hw->ppi1_pa;
            case 1: return hw->ppi1_pb;
            case 2: return hw->in3;
            case 3: return hw->ppi1_ctrl;
        }
    }
    return 0xFFu;
}

static void amidar_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    AmidarHW *hw = (AmidarHW *)c->user;
    uint16_t a = addr & 0xBFFFu; /* mirror 0x4000 */

    if (a >= 0x8000u && a < 0x8800u) { c->mem[a] = val; return; }
    if (a >= 0x9000u && a < 0x9800u) { c->mem[0x9000u | (a & 0x03FFu)] = val; return; }
    if (a >= 0x9800u && a < 0xA000u) { c->mem[0x9800u | (a & 0x00FFu)] = val; return; }

    if (a >= 0xA000u && a < 0xA800u) {
        uint8_t bit = val & 1u;
        switch (a & 0x0038u) {
            case 0x00u: hw->bg_red = bit; break;
            case 0x08u:
                hw->irq_enable = bit;
                if (!bit) c->nmi_pending = 0u;
                break;
            case 0x10u: hw->flip_y = bit; break;
            case 0x18u: hw->flip_x = bit; break;
            case 0x20u: hw->bg_green = bit; break;
            case 0x28u: hw->bg_blue = bit; break;
            default: break; /* 0x30/0x38 coin counters */
        }
        return;
    }
    if (a >= 0xB000u && a < 0xB800u) {
        if (((a >> 4) & 3u) == 3u) {
            hw->ppi0_ctrl = val;
        }
        return;
    }
    if (a >= 0xB800u && a < 0xC000u) {
        switch ((a >> 4) & 3u) {
            case 0:
                hw->ppi1_pa = val;
                if (hw->audio) {
                    amidar_audio_set_latch(hw->audio, c->cycles, val);
                }
                hw->snd_cmds++;
                break;
            case 1:
                hw->ppi1_pb = val;
                if (hw->audio) {
                    amidar_audio_control_w(hw->audio, c->cycles, val);
                }
                break;
            case 3:
                hw->ppi1_ctrl = val;
                break;
            default:
                break;
        }
        return;
    }
}

void amidar_hw_attach(Z80CPU *cpu, AmidarHW *hw) {
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0x3FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x8000u, 0x87FFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x9000u, 0x93FFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x9800u, 0x98FFu, Z80_PAGE_RAM);

    cpu->hw_read    = amidar_hw_read;
    cpu->hw_write   = amidar_hw_write;
    cpu->port_read  = NULL;
    cpu->port_write = NULL;
    cpu->ram_exec   = NULL;
    cpu->user       = hw;
    cpu->bank_start = 0u;
    cpu->bank_end   = 0u;
}

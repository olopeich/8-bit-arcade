#include "hw.h"
#include "audio.h"

#include <string.h>

void cclimber_hw_init(CclimberHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->dsw = 0x00u;    /* 3 lives, 1C_1C, Bonus 30000 */
    hw->system = 0x10u; /* Active-HIGH inputs; bit 4 = Upright */
}

void cclimber_hw_attach(Z80CPU *cpu, CclimberHW *hw) {
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0x4FFFu, Z80_PAGE_ROM); /* 20 KB program ROM (cc11..cc07) */
    z80_set_pages(cpu, 0x8000u, 0x83FFu, Z80_PAGE_RAM); /* 1 KB work RAM */
    z80_set_pages(cpu, 0x8800u, 0x8BFFu, Z80_PAGE_RAM); /* Big sprite RAM (0x8800-0x88FF) + unused */
    z80_set_pages(cpu, 0x9000u, 0x93FFu, Z80_PAGE_RAM); /* Video RAM */
    z80_set_pages(cpu, 0x9800u, 0x9BFFu, Z80_PAGE_RAM); /* Scroll, sprite RAM, bigspritectrl */
    /* 0x9400-0x97FF (videoram mirror), 0x9C00-0x9FFF (colorram A5 mirror), 0xA000-0xBFFF go to hw_read/hw_write */

    cpu->hw_read = cclimber_hw_read;
    cpu->hw_write = cclimber_hw_write;
    cpu->port_read = cclimber_port_read;
    cpu->port_write = cclimber_port_write;
    cpu->user = hw;
}

uint8_t cclimber_hw_read(Z80CPU *c, uint16_t addr) {
    CclimberHW *hw = (CclimberHW *)c->user;
    hw->mmio_reads++;

    /* 0x9400-0x97FF mirror of videoram 0x9000-0x93FF */
    if (addr >= 0x9400u && addr < 0x9800u) {
        return c->mem[0x9000u | (addr & 0x03FFu)];
    }
    /* 0x9C00-0x9FFF colorram */
    if (addr >= 0x9C00u && addr < 0xA000u) {
        return c->mem[addr];
    }

    switch (addr) {
        case 0xA000u: return hw->p1;
        case 0xA800u: return hw->p2;
        case 0xB000u: return hw->dsw;
        case 0xB800u: return hw->system;
        default:      return 0xFFu;
    }
}

void cclimber_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    CclimberHW *hw = (CclimberHW *)c->user;
    hw->mmio_writes++;

    /* 0x9400-0x97FF mirror of videoram 0x9000-0x93FF */
    if (addr >= 0x9400u && addr < 0x9800u) {
        c->mem[0x9000u | (addr & 0x03FFu)] = val;
        return;
    }
    /* 0x9C00-0x9FFF colorram: A5 is not connected (MAME cclimber_colorram_w) */
    if (addr >= 0x9C00u && addr < 0xA000u) {
        uint16_t offs = addr & 0x03FFu;
        c->mem[0x9C00u | (offs & ~0x0020u)] = val;
        c->mem[0x9C00u | (offs |  0x0020u)] = val;
        return;
    }
    /* 0xA000-0xA007 LS259 mainlatch */
    if (addr >= 0xA000u && addr <= 0xA007u) {
        uint8_t bit = (uint8_t)(addr & 7u);
        uint8_t d0 = val & 1u;
        switch (bit) {
            case 0:
                hw->nmi_mask = d0;
                if (!d0) {
                    c->nmi_pending = 0u;
                }
                break;
            case 1:
                hw->flip_x = d0;
                break;
            case 2:
                hw->flip_y = d0;
                break;
            case 4:
                hw->sample_trigger = d0;
                if (hw->audio) {
                    cclimber_audio_sample_trigger_w((CclimberAudio *)hw->audio, d0, c->cycles);
                }
                break;
            default:
                break;
        }
        return;
    }
    if (addr == 0xA800u) {
        if (hw->audio) {
            cclimber_audio_sample_rate_w((CclimberAudio *)hw->audio, val, c->cycles);
        }
        return;
    }
    if (addr == 0xB000u) {
        if (hw->audio) {
            cclimber_audio_sample_volume_w((CclimberAudio *)hw->audio, val, c->cycles);
        }
        return;
    }
}

uint8_t cclimber_port_read(Z80CPU *c, uint16_t port) {
    CclimberHW *hw = (CclimberHW *)c->user;
    hw->port_reads++;
    uint8_t p = (uint8_t)(port & 0xFFu);
    if (p == 0x0Cu && hw->audio) {
        return cclimber_audio_ay_data_r((CclimberAudio *)hw->audio);
    }
    return 0xFFu;
}

void cclimber_port_write(Z80CPU *c, uint16_t port, uint8_t val) {
    CclimberHW *hw = (CclimberHW *)c->user;
    hw->port_writes++;
    uint8_t p = (uint8_t)(port & 0xFFu);
    if (!hw->audio) {
        return;
    }
    if (p == 0x08u) {
        cclimber_audio_ay_addr_w((CclimberAudio *)hw->audio, val, c->cycles);
    } else if (p == 0x09u) {
        cclimber_audio_ay_data_w((CclimberAudio *)hw->audio, val, c->cycles);
    }
}

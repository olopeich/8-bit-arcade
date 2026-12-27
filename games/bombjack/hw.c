#include "hw.h"
#include "z80_gen.h"

#include <string.h>

/* Exact Bomb Jack frame timing from MAME src/mame/tecmo/bombjack.cpp:
 *   CLOCK_X1 = 4.000 MHz (Main Z80)
 *   HTOTAL = 384, VTOTAL = 264, VBSTART = 240 -> 59.185606 Hz
 *   256 Z80 cycles per scanline, 67,584 cycles per frame
 *   VBlank NMI triggers at scanline 240 (61,440 cycles into frame)
 */
#define BOMBJACK_CYCLES_PER_LINE 256u
#define BOMBJACK_VBLANK_LINE     240u

static uint8_t bombjack_hw_read(Z80CPU *c, uint16_t addr) {
    BombjackHW *hw = (BombjackHW *)c->user;

    if (addr >= 0x9C00u && addr <= 0x9DFFu) {
        return hw->paletteram[addr & 0xFFu];
    }
    if (addr >= 0xB000u && addr <= 0xB7FFu) {
        switch (addr & 0x07u) {
            case 0: return hw->p1;
            case 1: return hw->p2;
            case 2: return hw->system_in;
            case 3: return 0xFFu; /* watchdog reset */
            case 4: return hw->sw1;
            case 5: return hw->sw2;
            default: return 0xFFu;
        }
    }
    return 0xFFu;
}

static void bombjack_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    BombjackHW *hw = (BombjackHW *)c->user;

    if (addr >= 0x9800u && addr <= 0x99FFu) {
        hw->spriteram[addr & 0x7Fu] = val;
        return;
    }
    if (addr >= 0x9A00u && addr <= 0x9BFFu) {
        hw->spritectrl[addr & 1u] = (uint8_t)(val & 0x0Fu);
        return;
    }
    if (addr >= 0x9C00u && addr <= 0x9DFFu) {
        hw->paletteram[addr & 0xFFu] = val;
        return;
    }
    if (addr >= 0x9E00u && addr <= 0x9FFFu) {
        hw->bg_image = (uint8_t)(val & 0x1Fu);
        return;
    }
    if (addr >= 0xB000u && addr <= 0xB7FFu) {
        switch (addr & 0x07u) {
            case 0:
                hw->nmi_on = (uint8_t)(val & 1u);
                if (!hw->nmi_on) {
                    c->nmi_pending = 0u;
                }
                break;
            case 3:
                hw->watchdog_en = (uint8_t)(val & 1u);
                break;
            case 4:
                hw->flip = (uint8_t)(val & 1u);
                break;
            default:
                break;
        }
        return;
    }
    if (addr >= 0xB800u && addr <= 0xBFFFu) {
        hw->snd_latch_writes++;
        if (hw->audio) {
            bombjack_audio_latch_w(hw->audio, c->cycles, val);
        }
        return;
    }
}

static uint8_t bombjack_port_read(Z80CPU *c, uint16_t port) {
    (void)c;
    (void)port;
    return 0xFFu;
}

static void bombjack_port_write(Z80CPU *c, uint16_t port, uint8_t val) {
    (void)c;
    (void)port;
    (void)val;
}

void bombjack_hw_init(BombjackHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->p1        = 0x00u; /* Active-HIGH */
    hw->p2        = 0x00u;
    hw->system_in = 0xF0u; /* bits 4..7 unused active-low (1) */
    hw->sw1       = 0xC0u; /* 1C/1C, 3 lives, Upright, Demo Sounds On */
    hw->sw2       = 0x50u; /* Bird Hard, Enemies Hard, Special Coin Easy */
}

void bombjack_hw_attach(Z80CPU *cpu, BombjackHW *hw) {
    cpu->user       = hw;
    cpu->hw_read    = bombjack_hw_read;
    cpu->hw_write   = bombjack_hw_write;
    cpu->port_read  = bombjack_port_read;
    cpu->port_write = bombjack_port_write;
    cpu->ram_exec   = NULL;

    /* MAME bombjack.cpp bombjack_map */
    z80_set_pages(cpu, 0x0000u, 0x7FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x8000u, 0x97FFu, Z80_PAGE_RAM); /* mainram + videoram + colorram */
    z80_set_pages(cpu, 0x9800u, 0xBFFFu, Z80_PAGE_HW);
    z80_set_pages(cpu, 0xC000u, 0xDFFFu, Z80_PAGE_ROM); /* 13.1r read-only data ROM */
    z80_set_pages(cpu, 0xE000u, 0xFFFFu, Z80_PAGE_HW);
}

void bombjack_hw_run_frame(Z80CPU *cpu, BombjackHW *hw, uint64_t target_cycles) {
    uint64_t base = cpu->cycles;
    uint64_t vb_cyc = base + BOMBJACK_VBLANK_LINE * BOMBJACK_CYCLES_PER_LINE;
    if (vb_cyc > target_cycles) {
        vb_cyc = target_cycles;
    }

    if (cpu->cycles < vb_cyc) {
        game_z80_run(cpu, vb_cyc);
        if (cpu->missing_hit || cpu->stop) {
            return;
        }
    }

    /* VBlank: assert Main NMI (if enabled) and Sound Z80 NMI */
    if (hw->nmi_on) {
        cpu->nmi_pending = 1u;
        hw->vblank_nmis++;
    }
    if (hw->audio) {
        bombjack_audio_vblank_nmi(hw->audio, cpu->cycles);
    }

    if (cpu->cycles < target_cycles) {
        game_z80_run(cpu, target_cycles);
    }
    if (hw->audio) {
        bombjack_audio_catchup_ctx(hw->audio, cpu->cycles);
    }
}

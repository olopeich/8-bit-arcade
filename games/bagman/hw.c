#include "hw.h"
#include "audio.h"

#include <string.h>

/* Clean-room PAL16R6 output: 6-bit bit-reversal of 56-state counter (0..54, 63). */
static uint8_t pal_rev6(uint8_t x) {
    uint8_t r = 0u;
    for (int i = 0; i < 6; i++) {
        r = (uint8_t)((r << 1) | ((x >> i) & 1u));
    }
    return r;
}

static uint8_t pal16r6_step(BagmanHW *hw) {
    uint8_t out = pal_rev6(hw->pal_state);
    if (hw->pal_state == 54u) {
        hw->pal_state = 63u;
    } else if (hw->pal_state == 63u) {
        hw->pal_state = 0u;
    } else {
        hw->pal_state = (uint8_t)((hw->pal_state + 1u) & 0x3Fu);
    }
    hw->pal_reads++;
    return out;
}

static uint8_t bagman_mmio_r(Z80CPU *c, uint16_t addr) {
    BagmanHW *hw = (BagmanHW *)c->user;
    hw->mmio_reads++;

    if (addr == 0xA000u) {
        return pal16r6_step(hw);
    }
    if (addr == 0xB000u) {
        return hw->dsw;
    }
    /* 0x9C00-0x9FFF unused, 0xA800 unused, 0xB800 watchdog reset */
    return 0xFFu;
}

static void bagman_mmio_w(Z80CPU *c, uint16_t addr, uint8_t val) {
    BagmanHW *hw = (BagmanHW *)c->user;
    hw->mmio_writes++;

    /* 0x9C00-0x9FFF: written to during init, unused */
    if (addr >= 0x9C00u && addr <= 0x9FFFu) {
        return;
    }

    /* 0xA000-0xA007: 74LS259 main latch (8H) */
    if (addr >= 0xA000u && addr <= 0xA007u) {
        uint8_t bit = (uint8_t)(addr & 7u);
        uint8_t v = val & 1u;
        hw->main_latch[bit] = v;
        switch (bit) {
            case 0:
                hw->irq_mask = v;
                if (!v) {
                    c->irq_pending = 0u;
                }
                break;
            case 1:
                hw->flip_x = v;
                break;
            case 2:
                hw->flip_y = v;
                break;
            case 3:
                /* Video enable is not connected on original Bagman PCB revisions. */
                break;
            case 4:
                hw->coin_counter = v;
                break;
            default:
                break;
        }
        return;
    }

    /* 0xA800-0xA807: 74LS259 speech latch (7H) driving TMSPROM / TMS5110A */
    if (addr >= 0xA800u && addr <= 0xA807u) {
        if (hw->audio) {
            bagman_audio_speech_latch_w(hw->audio, (uint8_t)(addr & 7u), val & 1u, c->cycles);
        }
        return;
    }
}

static uint8_t bagman_port_r(Z80CPU *c, uint16_t port) {
    BagmanHW *hw = (BagmanHW *)c->user;
    hw->port_reads++;
    uint8_t p = (uint8_t)(port & 0xFFu);
    if (p == 0x0Cu && hw->audio) {
        return bagman_audio_ay_data_r(hw->audio);
    }
    return 0xFFu;
}

static void bagman_port_w(Z80CPU *c, uint16_t port, uint8_t val) {
    BagmanHW *hw = (BagmanHW *)c->user;
    hw->port_writes++;
    uint8_t p = (uint8_t)(port & 0xFFu);
    if (!hw->audio) {
        return;
    }
    if (p == 0x08u) {
        bagman_audio_ay_addr_w(hw->audio, val, c->cycles);
    } else if (p == 0x09u) {
        bagman_audio_ay_data_w(hw->audio, val, c->cycles);
    }
}

static uint8_t on_ay_port_a_r(void *user) {
    const BagmanHW *hw = (const BagmanHW *)user;
    return hw->p1;
}

static uint8_t on_ay_port_b_r(void *user) {
    const BagmanHW *hw = (const BagmanHW *)user;
    return hw->p2;
}

void bagman_hw_init(BagmanHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->pal_state = 0u;
    hw->p1 = 0xFFu;
    hw->p2 = 0xFFu;
    hw->dsw = 0xFEu; /* 3 lives, 1C/1C, Easy, English, 30k, Upright */
}

void bagman_hw_attach(Z80CPU *cpu, BagmanHW *hw) {
    /* MAME src/mame/valadon/bagman.cpp main_map:
     *   0000-5FFF ROM
     *   6000-67FF RAM
     *   9000-93FF Video RAM
     *   9800-9BFF Color RAM (0x9800-0x981F = sprites)
     *   9C00-9FFF Unused (nopw)
     *   A000-BFFF MMIO
     */
    z80_set_pages(cpu, 0x0000u, 0x5FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x6000u, 0x67FFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x9000u, 0x93FFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x9800u, 0x9BFFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x9C00u, 0xBFFFu, Z80_PAGE_HW);

    cpu->hw_read = bagman_mmio_r;
    cpu->hw_write = bagman_mmio_w;
    cpu->port_read = bagman_port_r;
    cpu->port_write = bagman_port_w;
    cpu->ram_exec = NULL;
    cpu->user = hw;

    if (hw->audio) {
        bagman_audio_set_input_callbacks(hw->audio, on_ay_port_a_r, on_ay_port_b_r, hw);
    }
}

#include "hw.h"
#include "audio.h"

#include <string.h>

static void dma_exec(Z80CPU *c, MarioHW *hw) {
    MarioZ80DMA *d = &hw->state.dma;
    if (!d->enabled) {
        return;
    }
    uint32_t count = (uint32_t)d->block_len + 1u;
    uint16_t src = d->dir_a_to_b ? d->port_a_addr : d->port_b_addr;
    uint16_t dst = d->dir_a_to_b ? d->port_b_addr : d->port_a_addr;
    int8_t s_step = d->dir_a_to_b ? d->port_a_step : d->port_b_step;
    int8_t d_step = d->dir_a_to_b ? d->port_b_step : d->port_a_step;

    for (uint32_t i = 0; i < count; i++) {
        uint8_t val = c->mem[src];
        if (dst >= 0x6000u && dst <= 0x77FFu) {
            c->mem[dst] = val;
        }
        src = (uint16_t)(src + s_step);
        dst = (uint16_t)(dst + d_step);
    }
    hw->state.dma_count++;
}

static void dma_write(Z80CPU *c, MarioHW *hw, uint8_t val) {
    MarioZ80DMA *d = &hw->state.dma;

    if (d->state == 1u) { /* WR0 follow-up bytes: A_lo, A_hi, len_lo, len_hi */
        if (d->ext_mask & 0x08u) {
            d->port_a_addr = (uint16_t)((d->port_a_addr & 0xFF00u) | val);
            d->ext_mask &= (uint8_t)~0x08u;
        } else if (d->ext_mask & 0x10u) {
            d->port_a_addr = (uint16_t)((d->port_a_addr & 0x00FFu) | ((uint16_t)val << 8));
            d->ext_mask &= (uint8_t)~0x10u;
        } else if (d->ext_mask & 0x20u) {
            d->block_len = (uint16_t)((d->block_len & 0xFF00u) | val);
            d->ext_mask &= (uint8_t)~0x20u;
        } else if (d->ext_mask & 0x40u) {
            d->block_len = (uint16_t)((d->block_len & 0x00FFu) | ((uint16_t)val << 8));
            d->ext_mask &= (uint8_t)~0x40u;
        }
        if (d->ext_mask == 0u) d->state = 0u;
        return;
    }
    if (d->state == 2u || d->state == 3u) { /* WR1 / WR2 optional timing byte */
        d->state = 0u;
        return;
    }
    if (d->state == 4u) { /* WR3 optional mask/match bytes */
        if (d->ext_mask & 0x08u)      d->ext_mask &= (uint8_t)~0x08u;
        else if (d->ext_mask & 0x10u) d->ext_mask &= (uint8_t)~0x10u;
        if (d->ext_mask == 0u) d->state = 0u;
        return;
    }
    if (d->state == 5u) { /* WR4 follow-up bytes: B_lo, B_hi, int_ctrl */
        if (d->ext_mask & 0x04u) {
            d->port_b_addr = (uint16_t)((d->port_b_addr & 0xFF00u) | val);
            d->ext_mask &= (uint8_t)~0x04u;
        } else if (d->ext_mask & 0x08u) {
            d->port_b_addr = (uint16_t)((d->port_b_addr & 0x00FFu) | ((uint16_t)val << 8));
            d->ext_mask &= (uint8_t)~0x08u;
        } else if (d->ext_mask & 0x10u) {
            d->ext_mask &= (uint8_t)~0x10u;
        }
        if (d->ext_mask == 0u) d->state = 0u;
        return;
    }

    /* Base register decode (state == 0): check WR1/WR2 before WR0 since bit 7 is 0 for all three! */
    if ((val & 0x87u) == 0x04u) {
        /* WR1: Port A config */
        uint8_t mode = (uint8_t)((val >> 4) & 3u);
        d->port_a_step = (mode == 0u) ? -1 : ((mode == 1u) ? 1 : 0);
        if (val & 0x40u) d->state = 2u;
        return;
    }
    if ((val & 0x87u) == 0x00u) {
        /* WR2: Port B config */
        uint8_t mode = (uint8_t)((val >> 4) & 3u);
        d->port_b_step = (mode == 0u) ? -1 : ((mode == 1u) ? 1 : 0);
        if (val & 0x40u) d->state = 3u;
        return;
    }
    if ((val & 0x80u) == 0u) {
        /* WR0 */
        d->dir_a_to_b = (uint8_t)((val & 0x04u) ? 1u : 0u);
        d->ext_mask = (uint8_t)(val & 0x78u);
        if (d->ext_mask) d->state = 1u;
        return;
    }
    if ((val & 0x83u) == 0x80u) {
        /* WR3 */
        d->ext_mask = (uint8_t)(val & 0x18u);
        if (d->ext_mask) d->state = 4u;
        return;
    }
    if ((val & 0x83u) == 0x81u) {
        /* WR4 */
        d->ext_mask = (uint8_t)(val & 0x1Cu);
        if (d->ext_mask) d->state = 5u;
        return;
    }
    if ((val & 0xC7u) == 0x82u) {
        /* WR5 */
        d->rdy_active_hi = (uint8_t)((val & 0x08u) ? 1u : 0u);
        return;
    }
    if ((val & 0x83u) == 0x83u) {
        /* WR6 commands */
        switch (val) {
            case 0xC3u: /* Reset */
                memset(d, 0, sizeof(*d));
                d->port_a_step = 1;
                d->port_b_step = 1;
                d->dir_a_to_b = 1;
                break;
            case 0x87u: /* Enable DMA */
                d->enabled = 1u;
                if (d->rdy_line == d->rdy_active_hi) {
                    dma_exec(c, hw);
                }
                break;
            case 0x83u: /* Disable DMA */
                d->enabled = 0u;
                break;
            default:
                break;
        }
    }
}

static uint8_t mario_mmio_r(Z80CPU *c, uint16_t addr) {
    MarioHW *hw = (MarioHW *)c->user;
    if (addr == 0x7C00u) return hw->in0;
    if (addr == 0x7C80u) return hw->in1;
    if (addr == 0x7F80u) return hw->dsw;
    return 0xFFu;
}

static void mario_mmio_w(Z80CPU *c, uint16_t addr, uint8_t val) {
    MarioHW *hw = (MarioHW *)c->user;

    if (addr == 0x7C00u) {
        if (hw->audio) mario_audio_walk_w(hw->audio, c->cycles, 0);
        return;
    }
    if (addr == 0x7C80u) {
        if (hw->audio) mario_audio_walk_w(hw->audio, c->cycles, 1);
        return;
    }
    if (addr == 0x7D00u) {
        hw->state.scroll = val;
        return;
    }
    if (addr == 0x7E00u) {
        if (hw->audio) mario_audio_latch0_w(hw->audio, c->cycles, val);
        return;
    }
    if (addr >= 0x7E80u && addr <= 0x7E87u) {
        uint8_t bit = (uint8_t)(addr & 7u);
        uint8_t st = (uint8_t)(val & 1u);
        uint8_t prev = hw->state.latch[bit];
        hw->state.latch[bit] = st;

        switch (bit) {
            case 0: hw->state.gfx_bank = st; break;
            case 1: break; /* 2 PSL */
            case 2: hw->state.flip_screen = st; break;
            case 3: hw->state.palette_bank = st; break;
            case 4:
                hw->state.nmi_mask = st;
                if (!st) c->nmi_pending = 0u;
                break;
            case 5: {
                MarioZ80DMA *d = &hw->state.dma;
                d->rdy_line = st;
                if (st && !prev && d->enabled) {
                    dma_exec(c, hw);
                }
                break;
            }
            default: break; /* coin counters */
        }
        return;
    }
    if (addr >= 0x7F00u && addr <= 0x7F07u) {
        if (hw->audio) {
            mario_audio_samples_w(hw->audio, c->cycles, (uint8_t)(addr & 7u), (uint8_t)(val & 1u));
        }
        return;
    }
}

static uint8_t mario_port_r(Z80CPU *c, uint16_t port) {
    (void)c;
    (void)port;
    return 0xFFu;
}

static void mario_port_w(Z80CPU *c, uint16_t port, uint8_t val) {
    MarioHW *hw = (MarioHW *)c->user;
    if ((port & 0xFFu) == 0x00u) {
        dma_write(c, hw, val);
    }
}

void mario_hw_reset(MarioHW *hw) {
    memset(&hw->state, 0, sizeof(hw->state));
    hw->state.dma.port_a_step = 1;
    hw->state.dma.port_b_step = 1;
    hw->state.dma.dir_a_to_b = 1;
    hw->in0 = 0x00u; /* Active-HIGH */
    hw->in1 = 0x00u;
    hw->dsw = 0x00u; /* 3 lives, 1C/1C, 20k bonus, Easy */
}

void mario_hw_attach(Z80CPU *cpu, MarioHW *hw) {
    /* MAME mario.cpp:636-658:
     *   0000-5FFF ROM
     *   6000-77FF RAM (work, NVRAM, spriteram 7000-73FF, videoram 7400-77FF)
     *   7800-EFFF HW
     *   F000-FFFF ROM
     */
    z80_set_pages(cpu, 0x0000u, 0x5FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x6000u, 0x77FFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0x7800u, 0xEFFFu, Z80_PAGE_HW);
    z80_set_pages(cpu, 0xF000u, 0xFFFFu, Z80_PAGE_ROM);

    cpu->hw_read    = mario_mmio_r;
    cpu->hw_write   = mario_mmio_w;
    cpu->port_read  = mario_port_r;
    cpu->port_write = mario_port_w;
    cpu->ram_exec   = NULL;
    cpu->user       = hw;
}

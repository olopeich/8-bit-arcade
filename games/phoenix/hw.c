#include "hw.h"
#include "audio.h"

#include <string.h>

/* Phoenix video timing from MAME src/mame/phoenix/phoenix.h:
 *   CPU_CLOCK = 2.75 MHz, HTOTAL=352, VTOTAL=256, VBSTART=208
 *   Cycles/frame = 352 * 256 / 2 = 45,056
 *   Active cycles = 352 * 208 / 2 = 36,608
 */
#define PHOENIX_FRAME_CYCLES  45056u
#define PHOENIX_ACTIVE_CYCLES 36608u

void phoenix_hw_reset(PhoenixHW *hw) {
    memset(&hw->state, 0, sizeof(hw->state));
    hw->in0_low          = 0x0Fu; /* Coin/Start1/Start2 released (active-LOW) */
    hw->ctrl_p1          = 0x0Fu; /* Fire/Right/Left/Shield released */
    hw->ctrl_p2          = 0x0Fu;
    hw->dsw0_low         = 0x60u; /* 3 lives, 3K/30K, 1C/1C, SW1:6,7 off */
    hw->cabinet_cocktail = 0u;
}

static uint8_t phoenix_hw_read(Z80CPU *c, uint16_t addr) {
    PhoenixHW *hw = (PhoenixHW *)c->user;
    if (!hw) {
        return 0xFFu;
    }
    if (addr >= 0x7000u && addr <= 0x73FFu) {
        uint8_t ctrl = hw->state.cocktail_mode ? hw->ctrl_p2 : hw->ctrl_p1;
        return (uint8_t)((hw->in0_low & 0x0Fu) | ((ctrl & 0x0Fu) << 4));
    }
    if (addr >= 0x7800u && addr <= 0x7BFFu) {
        uint64_t phase = c->cycles % PHOENIX_FRAME_CYCLES;
        uint8_t vblank_bit = (phase >= PHOENIX_ACTIVE_CYCLES) ? 0x00u : 0x80u;
        if (vblank_bit == 0u) {
            hw->state.vblank_polls++;
        }
        return (uint8_t)((hw->dsw0_low & 0x7Fu) | vblank_bit);
    }
    return 0xFFu;
}

static void phoenix_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    PhoenixHW *hw = (PhoenixHW *)c->user;
    if (!hw) {
        return;
    }
    if (addr >= 0x5000u && addr <= 0x53FFu) {
        uint8_t new_pg = (uint8_t)(val & 1u);
        if (new_pg != hw->state.vram_pg_index) {
            memcpy(hw->state.vram_pages[hw->state.vram_pg_index], &c->mem[0x4000], 0x1000);
            memcpy(&c->mem[0x4000], hw->state.vram_pages[new_pg], 0x1000);
            hw->state.vram_pg_index = new_pg;
            hw->state.cocktail_mode = (new_pg && hw->cabinet_cocktail) ? 1u : 0u;
        }
        hw->state.palette_bank = (uint8_t)((val >> 1) & 1u);
        return;
    }
    if (addr >= 0x5800u && addr <= 0x5BFFu) {
        hw->state.scrollx = val;
        return;
    }
    if (addr >= 0x6000u && addr <= 0x63FFu) {
        if (hw->audio) {
            phoenix_audio_control_a_w(hw->audio, c->cycles, val);
        }
        return;
    }
    if (addr >= 0x6800u && addr <= 0x6BFFu) {
        if (hw->audio) {
            phoenix_audio_control_b_w(hw->audio, c->cycles, val);
        }
        return;
    }
}

void phoenix_hw_attach(Z80CPU *cpu, PhoenixHW *hw) {
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0x3FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x4000u, 0x4FFFu, Z80_PAGE_RAM);

    cpu->user       = hw;
    cpu->hw_read    = phoenix_hw_read;
    cpu->hw_write   = phoenix_hw_write;
    cpu->port_read  = NULL;
    cpu->port_write = NULL;
    cpu->ram_exec   = NULL;
}

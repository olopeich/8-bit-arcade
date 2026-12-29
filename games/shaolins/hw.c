#include "hw.h"
#include "audio.h"
#include "m6809_gen.h"

#include <string.h>

/* Clean-room Shao-lin's Road (Konami GX477) hardware map (BSD-3-Clause).
 * Reference specification: MAME src/mame/konami/shaolins.cpp.
 */

void shaolins_hw_reset(ShaolinsHW *hw) {
    memset(&hw->state, 0, sizeof(hw->state));
    hw->state.scanline    = 16u;
    hw->state.next_ev_cyc = 16u * SHAOLINS_CYCLES_PER_LINE;
    hw->system_in  = 0xFFu;
    hw->p1_in      = 0xFFu;
    hw->p2_in      = 0xFFu;
    hw->dsw1       = 0xFFu; /* Coin A/B 1C/1C */
    hw->dsw2       = 0x5Au; /* 3 lives, Upright, 30k/70k, Medium, Demo Sounds ON */
    hw->dsw3       = 0x0Fu; /* Flip OFF, Upright Single, Service OFF */
    hw->coin_prev  = 0u;
    hw->coin_pulse = 0u;
}

uint8_t shaolins_hw_read(M6809CPU *c, uint16_t addr) {
    const ShaolinsHW *hw = (const ShaolinsHW *)c->hw_ctx;
    if (addr >= 0x0200u && addr <= 0x02FFu) {
        return (uint8_t)((c->cycles / SHAOLINS_CYCLES_PER_LINE) % SHAOLINS_TOTAL_LINES);
    }
    switch (addr) {
        case 0x0500u: return hw->dsw2;
        case 0x0600u: return hw->dsw3;
        case 0x0700u: return hw->system_in;
        case 0x0701u: return hw->p1_in;
        case 0x0702u: return hw->p2_in;
        case 0x0703u: return hw->dsw1;
        default:      return 0xFFu;
    }
}

void shaolins_hw_write(M6809CPU *c, uint16_t addr, uint8_t val) {
    ShaolinsHW *hw = (ShaolinsHW *)c->hw_ctx;
    switch (addr) {
        case 0x0000u:
            hw->state.nmi_enable      = val;
            hw->state.flip_screen     = (uint8_t)(val & 0x01u);
            hw->state.coin_counter[0] = (uint8_t)((val >> 3) & 1u);
            hw->state.coin_counter[1] = (uint8_t)((val >> 4) & 1u);
            break;
        case 0x0100u:
            /* Watchdog reset */
            break;
        case 0x0300u:
            if (hw->audio) {
                shaolins_audio_sn1_w(hw->audio, c->cycles, val);
            }
            break;
        case 0x0400u:
            if (hw->audio) {
                shaolins_audio_sn2_w(hw->audio, c->cycles, val);
            }
            break;
        case 0x0800u:
        case 0x1000u:
            /* SN76489A latches (same value written directly to 0x0300/0x0400) */
            break;
        case 0x1800u:
            hw->state.palettebank = (uint8_t)(val & 0x07u);
            break;
        case 0x2000u:
            hw->state.scroll = val;
            break;
        default:
            break;
    }
}

void shaolins_hw_attach(M6809CPU *cpu, ShaolinsHW *hw) {
    cpu->bank_start = 0u;
    cpu->bank_end   = 0u;
    cpu->rom_bank   = 0u;
    cpu->hw_read    = shaolins_hw_read;
    cpu->hw_write   = shaolins_hw_write;
    cpu->ram_exec   = NULL;
    cpu->hw_ctx     = hw;

    /* MAME shaolins.cpp:314-337 prg_map */
    m6809_map_pages(cpu, 0x00u, 0x27u, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(cpu, 0x28u, 0x3Fu, M6809_PAGE_RAM, M6809_PAGE_RAM);
    m6809_map_pages(cpu, 0x40u, 0xFFu, M6809_PAGE_ROM, M6809_PAGE_ROM);
}

/* Scanline scheduler:
 *   - NMI from 16V at scanlines 16, 48, 80, 112, 144, 176, 208, 240 when (nmi_enable & 0x02)
 *   - IRQ on VBlank at scanline 240
 */
void shaolins_hw_step_frame(M6809CPU *cpu, ShaolinsHW *hw, uint64_t target_cycles) {
    while (!cpu->stop && cpu->cycles < target_cycles) {
        if (cpu->cycles >= hw->state.next_ev_cyc) {
            if (hw->state.scanline == 240u) {
                m6809_hold_irq(cpu);
                hw->state.irq_count++;
            }
            if (hw->state.nmi_enable & 0x02u) {
                m6809_set_nmi(cpu, 1);
                m6809_set_nmi(cpu, 0);
                hw->state.nmi_count++;
            }
            if (hw->state.scanline == 240u) {
                hw->state.scanline     = 16u;
                hw->state.next_ev_cyc += 40u * SHAOLINS_CYCLES_PER_LINE;
            } else {
                hw->state.scanline    += 32u;
                hw->state.next_ev_cyc += 32u * SHAOLINS_CYCLES_PER_LINE;
            }
        }

        uint64_t slice_end = (hw->state.next_ev_cyc < target_cycles) ? hw->state.next_ev_cyc : target_cycles;
        game_m6809_run(cpu, slice_end);
    }
}

#include "hw.h"
#include "audio.h"
#include "m6809_gen.h"

#include <string.h>

void ironhors_hw_reset(IronhorsHW *hw) {
    memset(&hw->state, 0, sizeof(hw->state));
    hw->system_in = 0xFFu;
    hw->p1_in     = 0xFFu;
    hw->p2_in     = 0xFFu;
    hw->dsw1      = 0xFFu; /* 1C/1C Coin A & B */
    hw->dsw2      = 0x5Au; /* 3 lives, Upright, 30K/70K+, Normal, Demo Sounds ON */
    hw->dsw3      = 0xFEu; /* Flip OFF, Upright Single, Power/Attack/Squat */
}

uint8_t ironhors_hw_read(M6809CPU *c, uint16_t addr) {
    IronhorsHW *hw = (IronhorsHW *)c->hw_ctx;
    switch (addr) {
        case 0x0900u: return hw->dsw3;
        case 0x0A00u: return hw->dsw2;
        case 0x0B00u: return hw->dsw1;
        case 0x0B01u: return hw->p2_in;
        case 0x0B02u: return hw->p1_in;
        case 0x0B03u: return hw->system_in;
        default:      return 0xFFu;
    }
}

void ironhors_hw_write(M6809CPU *c, uint16_t addr, uint8_t val) {
    IronhorsHW *hw = (IronhorsHW *)c->hw_ctx;
    if (addr == 0x0003u) {
        hw->state.charbank = (uint8_t)(val & 0x03u);
        hw->state.spriterambank = (uint8_t)((val & 0x08u) ? 1u : 0u);
        return;
    }
    if (addr == 0x0800u) {
        hw->state.sound_cmd_count++;
        if (hw->audio) {
            ironhors_audio_latch_w(hw->audio, c->cycles, val);
        }
        return;
    }
    if (addr == 0x0900u) {
        hw->state.sound_irq_count++;
        if (hw->audio) {
            ironhors_audio_irq_trigger(hw->audio, c->cycles);
        }
        return;
    }
    if (addr == 0x0A00u) {
        hw->state.palettebank = (uint8_t)(val & 0x07u);
        return;
    }
    if (addr == 0x0B00u) {
        hw->state.flip_screen = (uint8_t)((~val & 0x08u) ? 1u : 0u);
        return;
    }
    /* 0x1800, 0x1A00..0x1A01, 0x1C00..0x1DFF: NOP writes */
}

void ironhors_hw_attach(M6809CPU *cpu, IronhorsHW *hw) {
    cpu->bank_start = 0u;
    cpu->bank_end   = 0u;
    cpu->rom_bank   = 0u;
    cpu->hw_read    = ironhors_hw_read;
    cpu->hw_write   = ironhors_hw_write;
    cpu->ram_exec   = NULL;
    cpu->hw_ctx     = hw;

    /* MAME ironhors.cpp:536-565 master_map */
    m6809_map_pages(cpu, 0x00u, 0x00u, M6809_PAGE_RAM, M6809_PAGE_RAM_NOTIFY);
    m6809_map_pages(cpu, 0x01u, 0x1Fu, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(cpu, 0x20u, 0x3Fu, M6809_PAGE_RAM, M6809_PAGE_RAM);
    m6809_map_pages(cpu, 0x40u, 0xFFu, M6809_PAGE_ROM, M6809_PAGE_ROM);
}

void ironhors_hw_run_frame(M6809CPU *cpu, IronhorsHW *hw, uint64_t target_cycles) {
    uint64_t start_cyc = cpu->cycles;
    if (target_cycles <= start_cyc) {
        return;
    }
    uint64_t span = target_cycles - start_cyc;
    const int num_sl = 264;

    /* MAME ironhors.cpp:502-516 scanline_tick:
     *   scanline == 240 && (frame_number & 1) == 0 -> FIRQ HOLD if (mem[0x0004] & 4)
     *   else if ((scanline + 16) % 64) == 0        -> NMI pulse if (mem[0x0004] & 1)
     */
    for (int sl = 0; sl < num_sl; sl++) {
        uint64_t sl_target = start_cyc + ((span * (uint64_t)(sl + 1)) / (uint64_t)num_sl);
        uint8_t ie = cpu->mem[0x0004];

        if (sl == 240 && (hw->state.frame_num & 1u) == 0u) {
            if (ie & 0x04u) {
                m6809_hold_firq(cpu);
                hw->state.firq_count++;
            }
        } else if (((sl + 16) % 64) == 0) {
            if (ie & 0x01u) {
                m6809_set_nmi(cpu, 1);
                m6809_set_nmi(cpu, 0);
                hw->state.nmi_count++;
            }
        }

        if (cpu->cycles < sl_target) {
            game_m6809_run(cpu, sl_target);
        }
        if (cpu->missing_hit || cpu->stop) {
            return;
        }
    }

    hw->state.frame_num++;
}

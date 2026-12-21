#include "hw.h"
#include "z80_gen.h"

#include <string.h>

static void sync_irq_line(Z80CPU *cpu, const GberetHW *hw) {
    cpu->irq_pending = (hw->irq_line || hw->firq_line) ? 1u : 0u;
}

static uint8_t gberet_read_hw(Z80CPU *cpu, uint16_t addr) {
    const GberetHW *hw = (const GberetHW *)cpu->user;
    if (!hw) {
        return 0xFFu;
    }
    if (addr >= 0xE000u && addr <= 0xE03Fu) {
        return hw->scroll[addr & 0x3Fu];
    }
    switch (addr) {
        case 0xF200u: return hw->dsw2;
        case 0xF400u: return hw->dsw3;
        case 0xF600u: return hw->dsw1;
        case 0xF601u: return hw->p2;
        case 0xF602u: return hw->p1;
        case 0xF603u: return hw->sys;
        default:      return 0xFFu;
    }
}

static void gberet_write_hw(Z80CPU *cpu, uint16_t addr, uint8_t val) {
    GberetHW *hw = (GberetHW *)cpu->user;
    if (!hw) {
        return;
    }
    if (addr >= 0xE000u && addr <= 0xE03Fu) {
        hw->scroll[addr & 0x3Fu] = val;
        return;
    }
    if (addr >= 0xE040u && addr <= 0xE047u) {
        uint8_t reg = (uint8_t)(addr & 7u);
        if (reg == 4u) {
            uint8_t falling = (uint8_t)((uint8_t)~val & hw->ctrl[4]);
            if (falling & 0x02u) {
                hw->irq_line = 0u;
            }
            if (falling & 0x04u) {
                hw->firq_line = 0u;
            }
            sync_irq_line(cpu, hw);
            if (falling & 0x01u) {
                cpu->nmi_pending = 0u;
            }
            if ((val ^ hw->ctrl[4]) & 0x08u) {
                hw->flip_screen = (uint8_t)((val >> 3) & 1u);
            }
        }
        hw->ctrl[reg] = val;
        return;
    }
    switch (addr) {
        case 0xF000u:
            hw->coin_counter = val;
            break;
        case 0xF200u:
            hw->sound_latch = val;
            break;
        case 0xF400u:
            hw->sound_writes++;
            if (hw->audio) {
                gberet_audio_write(hw->audio, cpu->cycles, hw->sound_latch);
            }
            break;
        case 0xF600u:
            /* watchdog reset */
            break;
        default:
            break;
    }
}

void gberet_hw_init(GberetHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->p1 = 0xFFu;
    hw->p2 = 0xFFu;
    hw->sys = 0xFFu;
    hw->dsw1 = 0xFFu;
    hw->dsw2 = 0x4Au; /* 3 lives, upright, 50K/100K, normal, demo sounds ON */
    hw->dsw3 = 0x0Fu; /* flip off, single upright controls */
}

void gberet_hw_attach(Z80CPU *cpu, GberetHW *hw) {
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0xBFFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0xC000u, 0xDFFFu, Z80_PAGE_RAM);

    cpu->user = hw;
    cpu->hw_read = gberet_read_hw;
    cpu->hw_write = gberet_write_hw;
    cpu->port_read = NULL;
    cpu->port_write = NULL;
    cpu->ram_exec = NULL;
}

/* K005849 scanline timer (MAME k005849.cpp:125-150):
 *   Fires every 16 scanlines starting at line 0.
 *   - NMI: 8 times per frame at (scanline & 0x1F) == 0x10 when ctrl[4] bit 0 = 1.
 *   - VBlank (scanline 240):
 *       FIRQ on odd frames when ctrl[4] bit 2 = 1.
 *       IRQ every frame when ctrl[4] bit 1 = 1.
 *     Both feed Z80 IRQ0 via an ANY_HIGH merger.
 */
void gberet_hw_step_frame(Z80CPU *cpu, GberetHW *hw, uint64_t target_cycles) {
    while (!cpu->stop && cpu->cycles < target_cycles) {
        if (cpu->cycles >= hw->next_timer_cyc) {
            uint16_t sl = hw->timer_scanline;

            if ((hw->ctrl[4] & 0x01u) && (sl & 0x1Fu) == 0x10u) {
                cpu->nmi_pending = 1u;
                hw->nmi_count++;
            }
            if (sl == 240u) {
                if ((hw->ctrl[4] & 0x04u) && (hw->frame_number & 1u)) {
                    hw->firq_line = 1u;
                }
                if (hw->ctrl[4] & 0x02u) {
                    hw->irq_line = 1u;
                }
                if (hw->irq_line || hw->firq_line) {
                    sync_irq_line(cpu, hw);
                    hw->irq_count++;
                }
            }

            uint16_t next_sl = (uint16_t)(sl + 16u);
            uint32_t delta_sl;
            if (next_sl >= GBERET_TOTAL_LINES) {
                delta_sl = GBERET_TOTAL_LINES - sl;
                hw->timer_scanline = 0u;
                hw->frame_number++;
            } else {
                delta_sl = 16u;
                hw->timer_scanline = next_sl;
            }
            hw->next_timer_cyc += (uint64_t)delta_sl * GBERET_CYCLES_PER_LINE;
        }

        uint64_t slice_end = (hw->next_timer_cyc < target_cycles) ? hw->next_timer_cyc : target_cycles;
        game_z80_run(cpu, slice_end);
    }
}

#include "hw.h"
#include "z80_gen.h"

#include <stdio.h>
#include <string.h>

int commando_hw_load_roms(CommandoHW *hw, const char *rom_dir) {
    char path[512];
    snprintf(path, sizeof(path), "%s/vtb5.6l", rom_dir);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open IRQ PROM: %s\n", path);
        return 0;
    }
    size_t got = fread(hw->irq_prom, 1, sizeof(hw->irq_prom), fp);
    fclose(fp);
    if (got != sizeof(hw->irq_prom)) {
        fprintf(stderr, "[ERROR] Unexpected size in %s: %zu != %zu\n", path, got, sizeof(hw->irq_prom));
        return 0;
    }
    return 1;
}

static uint8_t commando_read_hw(Z80CPU *cpu, uint16_t addr) {
    const CommandoHW *hw = (const CommandoHW *)cpu->user;
    if (!hw) {
        return 0xFFu;
    }
    switch (addr) {
        case 0xC000u: return hw->sys;
        case 0xC001u: return hw->p1;
        case 0xC002u: return hw->p2;
        case 0xC003u: return hw->dsw1;
        case 0xC004u: return hw->dsw2;
        default:      return 0xFFu;
    }
}

static void commando_write_hw(Z80CPU *cpu, uint16_t addr, uint8_t val) {
    CommandoHW *hw = (CommandoHW *)cpu->user;
    if (!hw) {
        return;
    }
    switch (addr) {
        case 0xC800u:
            hw->snd_latch_writes++;
            if (hw->audio) {
                commando_audio_latch_w(hw->audio, cpu->cycles, val);
            }
            break;
        case 0xC804u:
            hw->control = val;
            hw->flip_screen = (val & 0x80u) ? 1u : 0u;
            if (hw->audio) {
                commando_audio_reset_line(hw->audio, cpu->cycles, (val & 0x10u) != 0u);
            }
            break;
        case 0xC806u:
            memcpy(hw->spr_buf, &cpu->mem[0xFE00], sizeof(hw->spr_buf));
            hw->spr_dma_count++;
            break;
        case 0xC808u:
        case 0xC809u:
            hw->scroll_x[addr & 1u] = val;
            break;
        case 0xC80Au:
        case 0xC80Bu:
            hw->scroll_y[addr & 1u] = val;
            break;
        default:
            break;
    }
}

void commando_hw_init(CommandoHW *hw) {
    uint8_t prom_copy[0x100];
    memcpy(prom_copy, hw->irq_prom, sizeof(prom_copy));
    memset(hw, 0, sizeof(*hw));
    memcpy(hw->irq_prom, prom_copy, sizeof(prom_copy));
    hw->sys = 0xFFu;
    hw->p1  = 0xFFu;
    hw->p2  = 0xFFu;
    hw->dsw1 = 0xFFu; /* Forest 1, 3 lives, 1C_1C both slots */
    hw->dsw2 = 0x1Fu; /* 10K/50K+, demo sounds ON, normal, flip off, upright */
}

void commando_hw_attach(Z80CPU *cpu, CommandoHW *hw) {
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0xBFFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0xD000u, 0xFFFFu, Z80_PAGE_RAM);

    cpu->user = hw;
    cpu->hw_read = commando_read_hw;
    cpu->hw_write = commando_write_hw;
    cpu->port_read = NULL;
    cpu->port_write = NULL;
    cpu->ram_exec = NULL;
}

/* Interrupt timing from vtb5.6l PROM (MAME commando.cpp:524-541):
 *   bit 3 (0x08): main Z80 IM 0 RST vector (0xC7 | ((irq << 3) & 0x18))
 *                 -> 0x0008 at scanline 109, 0x0010 at scanline 240 (VBlank)
 *   bit 2 (0x04): sound Z80 IM 1 IRQ (4x/frame: scanlines 44, 109, 175, 240)
 */
void commando_hw_step_frame(Z80CPU *cpu, CommandoHW *hw, uint64_t target_cycles) {
    while (!cpu->stop && cpu->cycles < target_cycles) {
        if (cpu->cycles >= hw->next_line_cyc) {
            uint8_t irq = hw->irq_prom[hw->scanline & 0xFFu];
            if (irq & 0x08u) {
                cpu->irq_vec = (uint16_t)((irq << 3) & 0x18u);
                cpu->irq_pending = 1u;
                hw->main_irqs++;
            }
            if ((irq & 0x04u) && hw->audio) {
                commando_audio_irq(hw->audio, cpu->cycles);
            }

            /* Advance to next scanline that raises a main or sound IRQ (max 1 full frame) */
            uint32_t steps = 0u;
            do {
                hw->scanline++;
                if (hw->scanline >= COMMANDO_TOTAL_LINES) {
                    hw->scanline = 0u;
                }
                steps++;
            } while (steps < COMMANDO_TOTAL_LINES && (hw->irq_prom[hw->scanline & 0xFFu] & 0x0Cu) == 0u);
            hw->next_line_cyc += (uint64_t)steps * COMMANDO_CYCLES_PER_LINE;
        }

        uint64_t slice_end = (hw->next_line_cyc < target_cycles) ? hw->next_line_cyc : target_cycles;
        game_z80_run(cpu, slice_end);
    }
}

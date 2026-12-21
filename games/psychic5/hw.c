#include "hw.h"
#include "z80_gen.h"

#include <string.h>

void psychic5_hw_sync_bank(Z80CPU *cpu, const Psychic5HW *hw) {
    if (hw->bankrom) {
        uint32_t bank = (uint32_t)(hw->bank_latch & 3u);
        memcpy(&cpu->mem[0x8000], &hw->bankrom[bank * 0x4000u], 0x4000u);
    }
}

static uint8_t psychic5_read_hw(Z80CPU *cpu, uint16_t addr) {
    const Psychic5HW *hw = (const Psychic5HW *)cpu->user;
    if (!hw) return 0xFFu;

    if (addr >= 0xC000u && addr <= 0xDFFFu) {
        if ((hw->vram_page & 1u) == 0u) {
            if (addr < 0xD000u) return hw->bg_videoram[addr - 0xC000u];
            return hw->work_vram[addr - 0xD000u];
        } else {
            switch (addr) {
                case 0xC000u: return hw->sys;
                case 0xC001u: return hw->p1;
                case 0xC002u: return hw->p2;
                case 0xC003u: return hw->dsw1;
                case 0xC004u: return hw->dsw2;
                default: break;
            }
            if (addr >= 0xC308u && addr <= 0xC30Cu) return hw->bg_control[addr - 0xC308u];
            if (addr >= 0xC400u && addr <= 0xC5FFu) return hw->pal_sp[addr - 0xC400u];
            if (addr >= 0xC800u && addr <= 0xC9FFu) return hw->pal_bg[addr - 0xC800u];
            if (addr >= 0xCA00u && addr <= 0xCBFFu) return hw->pal_tx[addr - 0xCA00u];
            if (addr >= 0xD000u && addr <= 0xD7FFu) return hw->fg_videoram[addr - 0xD000u];
            return 0xFFu;
        }
    }

    if (addr == 0xF001u) return hw->f001_latch;
    if (addr == 0xF002u) return hw->bank_latch;
    if (addr == 0xF003u) return hw->vram_page;
    return 0xFFu;
}

static void psychic5_write_hw(Z80CPU *cpu, uint16_t addr, uint8_t val) {
    Psychic5HW *hw = (Psychic5HW *)cpu->user;
    if (!hw) return;

    if (addr >= 0xC000u && addr <= 0xDFFFu) {
        if ((hw->vram_page & 1u) == 0u) {
            if (addr < 0xD000u) hw->bg_videoram[addr - 0xC000u] = val;
            else hw->work_vram[addr - 0xD000u] = val;
        } else {
            if (addr >= 0xC308u && addr <= 0xC30Cu)      hw->bg_control[addr - 0xC308u] = val;
            else if (addr >= 0xC400u && addr <= 0xC5FFu) hw->pal_sp[addr - 0xC400u] = val;
            else if (addr >= 0xC800u && addr <= 0xC9FFu) hw->pal_bg[addr - 0xC800u] = val;
            else if (addr >= 0xCA00u && addr <= 0xCBFFu) hw->pal_tx[addr - 0xCA00u] = val;
            else if (addr >= 0xD000u && addr <= 0xD7FFu) hw->fg_videoram[addr - 0xD000u] = val;
        }
        return;
    }

    switch (addr) {
        case 0xF000u:
            hw->snd_latch_writes++;
            if (hw->audio) {
                psychic5_audio_latch_w(hw->audio, cpu->cycles, val);
            }
            break;
        case 0xF001u:
            hw->f001_latch = val;
            if (val & 0x80u) {
                hw->flip_screen ^= 1u; /* MAME psychic5.cpp:589-592 toggles flip */
            }
            break;
        case 0xF002u:
            if (hw->bank_latch != val) {
                hw->bank_latch = val;
                psychic5_hw_sync_bank(cpu, hw);
                hw->bank_switches++;
            }
            break;
        case 0xF003u:
            hw->vram_page = val & 1u;
            hw->vram_switches++;
            break;
        case 0xF005u:
            hw->title_screen = val;
            break;
        default:
            break;
    }
}

void psychic5_hw_init(Psychic5HW *hw, const uint8_t *bankrom) {
    memset(hw, 0, sizeof(*hw));
    hw->bank_latch = 0xFFu;
    hw->vram_page = 0u;
    hw->sys = 0xFFu;
    hw->p1 = 0xFFu;
    hw->p2 = 0xFFu;
    hw->dsw1 = 0xEFu; /* 3 lives, demo sounds ON, upright, Normal, flip OFF */
    hw->dsw2 = 0xFFu; /* 1C_1C both slots, invuln OFF */
    hw->bankrom = bankrom;
}

void psychic5_hw_attach(Z80CPU *cpu, Psychic5HW *hw) {
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0x7FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x8000u, 0xBFFFu, Z80_PAGE_ROM); /* banked data window synced on 0xF002 */
    z80_set_pages(cpu, 0xE000u, 0xEFFFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0xF200u, 0xFFFFu, Z80_PAGE_RAM);

    psychic5_hw_sync_bank(cpu, hw);

    cpu->user = hw;
    cpu->hw_read = psychic5_read_hw;
    cpu->hw_write = psychic5_write_hw;
    cpu->port_read = NULL;
    cpu->port_write = NULL;
    cpu->ram_exec = NULL;
}

/* MAME psychic5.cpp:906-919:
 *   scanline 0   -> RST 0x08 (sprite buffer IRQ)
 *   scanline 240 -> RST 0x10 (vblank-out IRQ)
 */
void psychic5_hw_step_frame(Z80CPU *cpu, Psychic5HW *hw, uint64_t target_cycles) {
    while (!cpu->stop && cpu->cycles < target_cycles) {
        if (cpu->cycles >= hw->next_line_cyc) {
            if (hw->scanline == 0u) {
                cpu->irq_vec = 0x0008u;
                cpu->irq_pending = 1u;
                hw->main_irqs++;
                hw->scanline = 240u;
                hw->next_line_cyc += 240u * PSYCHIC5_CYCLES_PER_LINE;
            } else {
                cpu->irq_vec = 0x0010u;
                cpu->irq_pending = 1u;
                hw->main_irqs++;
                hw->scanline = 0u;
                hw->next_line_cyc += (PSYCHIC5_TOTAL_LINES - 240u) * PSYCHIC5_CYCLES_PER_LINE;
            }
        }

        uint64_t slice_end = (hw->next_line_cyc < target_cycles) ? hw->next_line_cyc : target_cycles;
        game_z80_run(cpu, slice_end);
    }
}

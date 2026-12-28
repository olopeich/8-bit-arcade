#include "hw.h"
#include "m6502_gen.h"

#include <string.h>

void atetris_hw_reset(AtetrisHW *hw) {
    memset(&hw->state, 0, sizeof(hw->state));
    slapstic101_reset(&hw->state.slapstic);
    /* Blank parallel X2804 EEPROM initializes to 0xFF */
    memset(hw->state.eeprom, 0xFF, sizeof(hw->state.eeprom));
    hw->state.eeprom_unlocked = 0u;
    hw->state.vblank          = 0u;
    hw->state.coin_counters   = 0u;
    hw->in0_buttons           = 0u;
    hw->in1                   = 0u;
    hw->irq_count             = 0u;
}

static uint8_t atetris_hw_read(M6502CPU *c, uint16_t addr) {
    AtetrisHW *hw = (AtetrisHW *)c->hw_ctx;

    /* 0x2000..0x23FF: 256 B Palette RAM (mirrored) */
    if (addr >= 0x2000u && addr < 0x2400u) {
        return c->mem[0x2000u + (addr & 0x00FFu)];
    }

    /* 0x2400..0x25FF: 512 B X2804 EEPROM */
    if (addr >= 0x2400u && addr < 0x2600u) {
        return hw->state.eeprom[addr - 0x2400u];
    }

    /* 0x2800..0x2BFF: Dual POKEY (mirror 0x03E0) */
    if (addr >= 0x2800u && addr < 0x2C00u) {
        int chip    = (addr & 0x0010u) ? 1 : 0;
        uint8_t reg = (uint8_t)(addr & 0x000Fu);
        if (hw->audio) {
            if (reg == 0x08u) {
                /* ALLPOT: POKEY #1 = IN0 (bit 6 active-LOW VBlank), POKEY #2 = IN1 */
                if (chip == 0) {
                    uint8_t in0 = (uint8_t)(hw->in0_buttons | (hw->state.vblank ? 0x00u : 0x40u));
                    hw->audio->pokey[0].allpot_in = in0;
                } else {
                    hw->audio->pokey[1].allpot_in = hw->in1;
                }
            }
            return atetris_audio_read(hw->audio, c->cycles, chip, reg);
        }
        return 0xFFu;
    }

    /* 0x4000..0x7FFF: Banked ROM with Slapstic 137412-101 monitoring 0x6000..0x7FFF */
    if (addr >= 0x4000u && addr < 0x8000u) {
        uint8_t bank = slapstic101_bank(&hw->state.slapstic);
        uint8_t val  = hw->prg_rom[(uint32_t)bank * 0x4000u + (uint32_t)(addr - 0x4000u)];
        if (addr >= 0x6000u) {
            slapstic101_access(&hw->state.slapstic, addr);
        }
        return val;
    }

    return 0xFFu;
}

static void atetris_hw_write(M6502CPU *c, uint16_t addr, uint8_t val) {
    AtetrisHW *hw = (AtetrisHW *)c->hw_ctx;

    /* 0x2000..0x23FF: 256 B Palette RAM (mirrored) */
    if (addr >= 0x2000u && addr < 0x2400u) {
        c->mem[0x2000u + (addr & 0x00FFu)] = val;
        return;
    }

    /* 0x2400..0x25FF: 512 B X2804 EEPROM (lock_after_write) */
    if (addr >= 0x2400u && addr < 0x2600u) {
        if (hw->state.eeprom_unlocked) {
            hw->state.eeprom[addr - 0x2400u] = val;
            hw->state.eeprom_unlocked = 0u;
        }
        return;
    }

    /* 0x2800..0x2BFF: Dual POKEY (mirror 0x03E0) */
    if (addr >= 0x2800u && addr < 0x2C00u) {
        int chip    = (addr & 0x0010u) ? 1 : 0;
        uint8_t reg = (uint8_t)(addr & 0x000Fu);
        if (hw->audio) {
            atetris_audio_write(hw->audio, c->cycles, chip, reg, val);
        }
        return;
    }

    /* 0x3000..0x33FF: Watchdog reset (nop) */
    if (addr >= 0x3000u && addr < 0x3400u) {
        return;
    }

    /* 0x3400..0x37FF: EEPROM unlock */
    if (addr >= 0x3400u && addr < 0x3800u) {
        hw->state.eeprom_unlocked = 1u;
        return;
    }

    /* 0x3800..0x3BFF: IRQ acknowledge */
    if (addr >= 0x3800u && addr < 0x3C00u) {
        m6502_set_irq(c, 0);
        return;
    }

    /* 0x3C00..0x3FFF: Coin counters */
    if (addr >= 0x3C00u && addr < 0x4000u) {
        hw->state.coin_counters = val;
        return;
    }

    /* 0x6000..0x7FFF: Slapstic bus monitor on writes */
    if (addr >= 0x6000u && addr < 0x8000u) {
        slapstic101_access(&hw->state.slapstic, addr);
        return;
    }
}

void atetris_hw_attach(M6502CPU *cpu, AtetrisHW *hw) {
    cpu->hw_read  = atetris_hw_read;
    cpu->hw_write = atetris_hw_write;
    cpu->hw_ctx   = hw;

    m6502_map_pages(cpu, 0x00u, 0x0Fu, M6502_PAGE_RAM, M6502_PAGE_RAM); /* 4 KB program RAM */
    m6502_map_pages(cpu, 0x10u, 0x1Fu, M6502_PAGE_RAM, M6502_PAGE_RAM); /* 4 KB playfield VRAM */
    m6502_map_pages(cpu, 0x20u, 0x3Fu, M6502_PAGE_HW,  M6502_PAGE_HW);  /* Palette, EEPROM, POKEYs, latches */
    m6502_map_pages(cpu, 0x40u, 0x5Fu, M6502_PAGE_HW,  M6502_PAGE_ROM); /* Banked ROM (lower half) */
    m6502_map_pages(cpu, 0x60u, 0x7Fu, M6502_PAGE_HW,  M6502_PAGE_HW);  /* Banked ROM + Slapstic tap */
    m6502_map_pages(cpu, 0x80u, 0xFFu, M6502_PAGE_RAM, M6502_PAGE_ROM); /* 32 KB fixed ROM */
}

void atetris_hw_run_frame(M6502CPU *cpu, AtetrisHW *hw, uint64_t target_cycles) {
    uint64_t frame_start = cpu->cycles;
    if (target_cycles <= frame_start) return;

    for (uint32_t sl = 0; sl < ATETRIS_LINES_PER_FRAME; sl++) {
        hw->state.vblank = (sl >= 240u) ? 1u : 0u;

        /* 32V interrupt timer: starts at 48, steps by 32 mod 256 */
        if (sl == 48u || sl == 112u || sl == 176u || sl == 240u) {
            m6502_set_irq(cpu, 1);
            hw->irq_count++;
        } else if (sl == 16u || sl == 80u || sl == 144u || sl == 208u) {
            m6502_set_irq(cpu, 0);
        }

        uint64_t line_end = frame_start + (uint64_t)(sl + 1u) * ATETRIS_CYCLES_PER_LINE;
        if (line_end > target_cycles) line_end = target_cycles;
        game_m6502_run(cpu, line_end);
        if (cpu->stop || cpu->missing_hit) break;
    }

    atetris_audio_catchup(cpu->cycles);
}

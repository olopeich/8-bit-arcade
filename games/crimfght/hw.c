#include "hw.h"
#include "m6809_gen.h"

#include <string.h>

void crimfght_hw_reset(CrimfghtHW *hw) {
    memset(&hw->state, 0, sizeof(hw->state));
    hw->in_system     = 0xFFu;
    hw->in_p1         = 0xFFu;
    hw->in_p2         = 0xFFu;
    hw->dsw1          = 0xFFu; /* 1C/1C */
    hw->dsw2          = 0x5Du; /* 3 lives (0x01), Normal (0x40), Demo Sounds ON (bit7=0) */
    hw->dsw3_low      = 0x0Fu; /* Flip Off, Service Off */
    hw->irq_count     = 0u;
    hw->snd_cmds      = 0u;
    hw->bank_switches = 0u;
}

static void crimfght_set_lines(M6809CPU *c, uint8_t data) {
    CrimfghtHW *hw = (CrimfghtHW *)c->hw_ctx;
    uint8_t bank = (uint8_t)(data & 0x0Fu);
    hw->state.rom_bank = bank;
    if (bank != c->rom_bank) {
        c->rom_bank = bank;
        memcpy(&c->mem[0x6000], &hw->prg_rom[(uint32_t)bank * 0x2000u], 0x2000u);
        hw->bank_switches++;
    }
    hw->state.woco = (uint8_t)((data >> 5) & 1u);
    hw->state.rmrd = (uint8_t)((data >> 6) & 1u);
    hw->state.init = (uint8_t)((data >> 7) & 1u);
    if (hw->video) {
        hw->video->k052109.st.rmrd_line = hw->state.rmrd;
    }
}

static uint8_t crimfght_hw_read(M6809CPU *c, uint16_t addr) {
    CrimfghtHW *hw = (CrimfghtHW *)c->hw_ctx;

    /* 0x0000..0x03FF: Palette RAM view (woco==1) or Work RAM (woco==0) */
    if (addr < 0x0400u) {
        return hw->state.woco ? hw->state.palram[addr] : c->mem[addr];
    }

    /* 0x2000..0x5FFF: I/O (priority over K052109/K051960!) */
    if (addr >= 0x3F80u && addr <= 0x3F8Bu) {
        switch (addr) {
            case 0x3F80u: return hw->in_system;
            case 0x3F81u: return hw->in_p1;
            case 0x3F82u: return hw->in_p2;
            case 0x3F83u: return hw->dsw2;
            case 0x3F84u: {
                uint8_t hi = (uint8_t)(0x10u
                    | (hw->state.woco ? 0x20u : 0u)
                    | (hw->state.rmrd ? 0x40u : 0u)
                    | (hw->state.init ? 0x80u : 0u));
                return (uint8_t)((hw->dsw3_low & 0x0Fu) | hi);
            }
            case 0x3F85u: return 0xFFu; /* P3 */
            case 0x3F86u: return 0xFFu; /* P4 */
            case 0x3F87u: return hw->dsw1;
            default:      return 0xFFu; /* 0x3F88..0x3F8B watchdog read */
        }
    }

    /* 0x2000..0x5FFF: K052109 + K051937/K051960 */
    if (addr >= 0x2000u && addr < 0x6000u && hw->video) {
        uint16_t off = (uint16_t)(addr - 0x2000u);
        if (!hw->video->k052109.st.rmrd_line) {
            if (off >= 0x3800u && off < 0x3808u) {
                return k051937_r(&hw->video->k051960, (uint16_t)(off - 0x3800u), c->cycles);
            }
            if (off < 0x3C00u) {
                return k052109_read(&hw->video->k052109, off);
            }
            return k051960_r(&hw->video->k051960, (uint16_t)(off - 0x3C00u));
        }
        return k052109_read(&hw->video->k052109, off);
    }

    return 0xFFu;
}

static void crimfght_hw_write(M6809CPU *c, uint16_t addr, uint8_t val) {
    CrimfghtHW *hw = (CrimfghtHW *)c->hw_ctx;

    /* 0x0000..0x03FF: Palette RAM view (woco==1) or Work RAM (woco==0) */
    if (addr < 0x0400u) {
        if (hw->state.woco) {
            hw->state.palram[addr] = val;
        } else {
            c->mem[addr] = val;
        }
        return;
    }

    /* 0x3F88..0x3F8B: coin counters; 0x3F8C..0x3F8F: sound latch + Z80 IRQ */
    if (addr >= 0x3F88u && addr <= 0x3F8Bu) {
        hw->state.coin_counters = val;
        return;
    }
    if (addr >= 0x3F8Cu && addr <= 0x3F8Fu) {
        hw->snd_cmds++;
        crimfght_audio_command_w(hw->audio, c->cycles, val);
        return;
    }

    /* 0x2000..0x5FFF: K052109 + K051937/K051960 */
    if (addr >= 0x2000u && addr < 0x6000u && hw->video) {
        uint16_t off = (uint16_t)(addr - 0x2000u);
        if (off >= 0x3800u && off < 0x3808u) {
            uint8_t prev_ctl = hw->video->k051960.st.control;
            k051937_w(&hw->video->k051960, (uint16_t)(off - 0x3800u), val);
            if ((off == 0x3800u) && ((~val & prev_ctl) & 0x01u)) {
                m6809_set_irq(c, 0);
            }
            return;
        }
        if (off < 0x3C00u) {
            k052109_write(&hw->video->k052109, off, val);
            return;
        }
        k051960_w(&hw->video->k051960, (uint16_t)(off - 0x3C00u), val);
        return;
    }
}

void crimfght_hw_attach(M6809CPU *cpu, CrimfghtHW *hw) {
    cpu->hw_read    = crimfght_hw_read;
    cpu->hw_write   = crimfght_hw_write;
    cpu->set_lines  = crimfght_set_lines;
    cpu->hw_ctx     = hw;
    cpu->bank_start = 0x6000u;
    cpu->bank_end   = 0x8000u;

    m6809_map_pages(cpu, 0x00u, 0x03u, M6809_PAGE_HW,  M6809_PAGE_HW);  /* Palette / Work RAM view */
    m6809_map_pages(cpu, 0x04u, 0x1Fu, M6809_PAGE_RAM, M6809_PAGE_RAM); /* Work RAM */
    m6809_map_pages(cpu, 0x20u, 0x5Fu, M6809_PAGE_HW,  M6809_PAGE_HW);  /* K052109, K051960, I/O */
    m6809_map_pages(cpu, 0x60u, 0x7Fu, M6809_PAGE_RAM, M6809_PAGE_ROM); /* 8 KB banked ROM */
    m6809_map_pages(cpu, 0x80u, 0xFFu, M6809_PAGE_RAM, M6809_PAGE_ROM); /* 32 KB fixed ROM */
}

void crimfght_hw_run_frame(M6809CPU *cpu, CrimfghtHW *hw, uint64_t target_cycles) {
    uint64_t start = cpu->cycles;
    if (target_cycles <= start) return;
    uint64_t len = target_cycles - start;

    /* Run active display (224 / 264) */
    uint64_t vblank_cyc = start + (len * 224u) / 264u;
    game_m6809_run(cpu, vblank_cyc);
    if (cpu->stop || cpu->missing_hit) {
        crimfght_audio_catchup_ctx(hw->audio, cpu->cycles);
        return;
    }

    /* VBlank start: K051960 sprite DMA + IRQ */
    if (hw->video && k051960_on_vblank(&hw->video->k051960, cpu->cycles)) {
        m6809_set_irq(cpu, 1);
        hw->irq_count++;
    }

    game_m6809_run(cpu, target_cycles);
    crimfght_audio_catchup_ctx(hw->audio, cpu->cycles);
}

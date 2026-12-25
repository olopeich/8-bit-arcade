#include "hw.h"
#include "m6809_gen.h"

#include <string.h>

static uint8_t k007452_read(const ContraHW *hw, uint8_t offset) {
    switch (offset & 7u) {
        case 0: return (uint8_t)(hw->state.mul_result & 0xFFu);
        case 1: return (uint8_t)((hw->state.mul_result >> 8) & 0xFFu);
        case 2: return (uint8_t)(hw->state.div_remainder & 0xFFu);
        case 3: return (uint8_t)((hw->state.div_remainder >> 8) & 0xFFu);
        case 4: return (uint8_t)(hw->state.div_quotient & 0xFFu);
        case 5: return (uint8_t)((hw->state.div_quotient >> 8) & 0xFFu);
        default: return 0u;
    }
}

static void k007452_write(ContraHW *hw, uint8_t offset, uint8_t data) {
    if (offset < 6u) {
        hw->state.math_regs[offset] = data;
    }
    if (offset == 1u) {
        hw->state.mul_result = (uint16_t)hw->state.math_regs[0] * (uint16_t)hw->state.math_regs[1];
    } else if (offset == 5u) {
        uint16_t dividend = (uint16_t)(((uint16_t)hw->state.math_regs[4] << 8) | hw->state.math_regs[5]);
        uint16_t divisor  = (uint16_t)(((uint16_t)hw->state.math_regs[2] << 8) | hw->state.math_regs[3]);
        if (divisor == 0u) {
            hw->state.div_quotient  = 0xFFFFu;
            hw->state.div_remainder = 0x0000u;
        } else {
            hw->state.div_quotient  = (uint16_t)(dividend / divisor);
            hw->state.div_remainder = (uint16_t)(dividend % divisor);
        }
    }
}

void contra_hw_reset(ContraHW *hw) {
    memset(&hw->state, 0, sizeof(hw->state));
    hw->system_in = 0xFFu;
    hw->p1_in     = 0xFFu;
    hw->p2_in     = 0xFFu;
    hw->dsw1      = 0xFFu;
    hw->dsw2      = 0x5Au; /* 3 lives, bonus 30K/70K, Normal, Demo Sounds ON */
    hw->dsw3      = 0xFFu; /* Flip OFF, Service OFF, Stereo */
}

void contra_hw_set_bank(M6809CPU *cpu, ContraHW *hw, uint8_t bank) {
    bank &= 0x0Fu;
    hw->state.rom_bank = bank;
    cpu->rom_bank = bank;
    if (hw->main_rom) {
        memcpy(&cpu->mem[0x6000], hw->main_rom + (size_t)bank * 0x2000u, 0x2000u);
    }
}

static uint8_t contra_hw_read(M6809CPU *c, uint16_t addr) {
    ContraHW *hw = (ContraHW *)c->hw_ctx;
    if (addr >= 0x0008u && addr <= 0x000Fu) {
        return k007452_read(hw, (uint8_t)(addr - 0x0008u));
    }
    if (addr == 0x0010u) return hw->system_in;
    if (addr == 0x0011u) return hw->p1_in;
    if (addr == 0x0012u) return hw->p2_in;
    if (addr == 0x0014u) return hw->dsw1;
    if (addr == 0x0015u) return hw->dsw2;
    if (addr == 0x0016u) return hw->dsw3;
    if (addr == 0x001Eu) return 0xFFu; /* Watchdog reset read */
    if (addr >= 0x0020u && addr <= 0x005Fu) {
        return hw->state.k007121_scroll[0][addr - 0x0020u];
    }
    if (addr >= 0x0080u && addr <= 0x00BFu) {
        return hw->state.k007121_scroll[1][addr - 0x0080u];
    }
    return 0xFFu;
}

static void contra_hw_write(M6809CPU *c, uint16_t addr, uint8_t val) {
    ContraHW *hw = (ContraHW *)c->hw_ctx;
    if (addr <= 0x0007u) {
        uint8_t reg = (uint8_t)addr;
        uint8_t prev = hw->state.k007121_ctrl[0][reg];
        if (reg == 7u && ((~val & prev) & 0x02u)) {
            m6809_set_irq(c, 0);
        }
        hw->state.k007121_ctrl[0][reg] = val;
        return;
    }
    if (addr >= 0x0008u && addr <= 0x000Fu) {
        k007452_write(hw, (uint8_t)(addr - 0x0008u), val);
        return;
    }
    if (addr == 0x0018u) {
        hw->state.coin_counter_writes++;
        return;
    }
    if (addr == 0x001Au) {
        if (hw->audio) {
            contra_audio_irq_trigger(hw->audio, c->cycles);
        }
        return;
    }
    if (addr == 0x001Cu) {
        if (hw->audio) {
            contra_audio_latch_w(hw->audio, c->cycles, val);
        }
        return;
    }
    if (addr == 0x001Eu) {
        return; /* Watchdog reset write */
    }
    if (addr >= 0x0020u && addr <= 0x005Fu) {
        hw->state.k007121_scroll[0][addr - 0x0020u] = val;
        return;
    }
    if (addr >= 0x0060u && addr <= 0x0067u) {
        hw->state.k007121_ctrl[1][addr - 0x0060u] = val;
        return;
    }
    if (addr >= 0x0080u && addr <= 0x00BFu) {
        hw->state.k007121_scroll[1][addr - 0x0080u] = val;
        return;
    }
    if (addr == 0x7000u) {
        contra_hw_set_bank(c, hw, val);
        return;
    }
}

void contra_hw_attach(M6809CPU *cpu, ContraHW *hw) {
    cpu->bank_start = 0x6000u;
    cpu->bank_end   = 0x8000u;
    cpu->hw_read    = contra_hw_read;
    cpu->hw_write   = contra_hw_write;
    cpu->ram_exec   = NULL;
    cpu->hw_ctx     = hw;

    /* MAME contra.cpp:594-628 main_map */
    m6809_map_pages(cpu, 0x00u, 0x0Bu, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(cpu, 0x0Cu, 0x0Cu, M6809_PAGE_RAM, M6809_PAGE_RAM); /* Palette RAM 0x0C00..0x0CFF */
    m6809_map_pages(cpu, 0x0Du, 0x0Fu, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(cpu, 0x10u, 0x5Fu, M6809_PAGE_RAM, M6809_PAGE_RAM); /* Work, VRAM/CRAM, Sprite RAM */
    m6809_map_pages(cpu, 0x60u, 0x7Fu, M6809_PAGE_ROM, M6809_PAGE_HW);  /* Banked ROM; write 0x7000 */
    m6809_map_pages(cpu, 0x80u, 0xFFu, M6809_PAGE_ROM, M6809_PAGE_ROM); /* Fixed 32 KB ROM */
}

void contra_hw_run_frame(M6809CPU *cpu, ContraHW *hw, uint64_t target_cycles) {
    uint64_t frame_start = cpu->cycles;
    if (target_cycles <= frame_start) {
        return;
    }
    uint64_t frame_len  = target_cycles - frame_start;
    uint64_t vblank_cyc = frame_start + (frame_len * 240u) / 264u;

    game_m6809_run(cpu, vblank_cyc);

    /* VBlank (scanline 240): latch sprite buffers for both K007121 chips */
    uint16_t s0_off = (hw->state.k007121_ctrl[0][3] & 0x08u) ? 0x0800u : 0x0000u;
    uint16_t s1_off = (hw->state.k007121_ctrl[1][3] & 0x08u) ? 0x0800u : 0x0000u;
    memcpy(hw->state.sprite_buf[0], &cpu->mem[0x3000u + s0_off], 0x0800u);
    memcpy(hw->state.sprite_buf[1], &cpu->mem[0x5000u + s1_off], 0x0800u);

    if (hw->state.k007121_ctrl[0][7] & 0x02u) {
        m6809_set_irq(cpu, 1);
        hw->state.irq_count++;
    }

    if (!cpu->stop && !cpu->missing_hit) {
        game_m6809_run(cpu, target_cycles);
    }
    hw->state.frame_count++;
}

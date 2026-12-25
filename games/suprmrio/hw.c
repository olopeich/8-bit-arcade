#include "hw.h"
#include "m6502_gen.h"

#include <string.h>

void suprmrio_hw_reset(SuprmrioHW *hw) {
    memset(&hw->state, 0, sizeof(hw->state));
    hw->in0      = 0u;
    hw->in1      = 0u;
    hw->coins_in = 0u;
    hw->dsw0     = 0x10u; /* 1C/1C, 3 lives, bonus 200 coins, slow timer, 4 continue lives */
}

static uint8_t suprmrio_hw_read(M6502CPU *c, uint16_t addr) {
    SuprmrioHW *hw = (SuprmrioHW *)c->hw_ctx;

    if (addr < 0x2000u) {
        return c->mem[addr & 0x07FFu];
    }
    if (addr < 0x4000u) {
        return hw->ppu ? suprmrio_ppu_read(hw->ppu, addr) : 0xFFu;
    }
    if (addr == 0x4015u) {
        return hw->apu ? suprmrio_apu_read(hw->apu, c->cycles, addr) : 0x00u;
    }
    if (addr == 0x4016u) {
        if (hw->state.input_strobe & 1u) {
            hw->state.input_latch[0] = hw->in0;
        }
        uint8_t ret = (uint8_t)(hw->state.input_latch[0] & 1u);
        hw->state.input_latch[0] >>= 1;
        ret |= (uint8_t)(hw->coins_in | ((hw->dsw0 & 0x03u) << 3));
        return ret;
    }
    if (addr == 0x4017u) {
        if (hw->state.input_strobe & 1u) {
            hw->state.input_latch[1] = hw->in1;
        }
        uint8_t ret = (uint8_t)(hw->state.input_latch[1] & 1u);
        hw->state.input_latch[1] >>= 1;
        ret |= (uint8_t)(hw->dsw0 & ~0x03u);
        return ret;
    }
    if (addr >= 0x4020u && addr < 0x6000u) {
        return hw->state.coin_counter;
    }
    if (addr >= 0x6800u && addr < 0x8000u) {
        return c->mem[0x6000u | (addr & 0x07FFu)];
    }
    return 0xFFu;
}

static void suprmrio_hw_write(M6502CPU *c, uint16_t addr, uint8_t val) {
    SuprmrioHW *hw = (SuprmrioHW *)c->hw_ctx;

    if (addr < 0x2000u) {
        c->mem[addr & 0x07FFu] = val;
        return;
    }
    if (addr < 0x4000u) {
        if (hw->ppu) {
            suprmrio_ppu_write(hw->ppu, c, addr, val);
        }
        return;
    }
    if (addr == 0x4014u) {
        if (hw->ppu) {
            suprmrio_ppu_oam_dma(hw->ppu, c, val);
        }
        return;
    }
    if (addr == 0x4016u) {
        if (hw->ppu) {
            hw->ppu->st.chr_bank = (val & 0x04u) ? 1u : 0u;
        }
        if ((hw->state.input_strobe & 1u) && !(val & 1u)) {
            hw->state.input_latch[0] = hw->in0;
            hw->state.input_latch[1] = hw->in1;
        }
        hw->state.input_strobe = val;
        return;
    }
    if ((addr >= 0x4000u && addr <= 0x4013u) || addr == 0x4015u || addr == 0x4017u) {
        if (hw->apu) {
            suprmrio_apu_write(hw->apu, c->cycles, addr, val);
        }
        return;
    }
    if (addr >= 0x4020u && addr < 0x6000u) {
        hw->state.coin_counter = val;
        return;
    }
    if (addr >= 0x6800u && addr < 0x8000u) {
        c->mem[0x6000u | (addr & 0x07FFu)] = val;
        return;
    }
}

void suprmrio_hw_attach(M6502CPU *cpu, SuprmrioHW *hw) {
    cpu->hw_read  = suprmrio_hw_read;
    cpu->hw_write = suprmrio_hw_write;
    cpu->hw_ctx   = hw;

    m6502_map_pages(cpu, 0x00u, 0x07u, M6502_PAGE_RAM, M6502_PAGE_RAM); /* 2 KB internal RAM */
    m6502_map_pages(cpu, 0x08u, 0x1Fu, M6502_PAGE_HW,  M6502_PAGE_HW);  /* RAM mirrors */
    m6502_map_pages(cpu, 0x20u, 0x5Fu, M6502_PAGE_HW,  M6502_PAGE_HW);  /* PPU, APU, DMA, Inputs */
    m6502_map_pages(cpu, 0x60u, 0x67u, M6502_PAGE_RAM, M6502_PAGE_RAM); /* 2 KB VS. SRAM/NVRAM */
    m6502_map_pages(cpu, 0x68u, 0x7Fu, M6502_PAGE_HW,  M6502_PAGE_HW);  /* SRAM mirrors */
    m6502_map_pages(cpu, 0x80u, 0xFFu, M6502_PAGE_ROM, M6502_PAGE_ROM); /* 32 KB PRG ROM */
}

void suprmrio_hw_run_frame(M6502CPU *cpu, SuprmrioHW *hw, uint64_t target_cycles) {
    uint64_t frame_start = cpu->cycles;
    if (target_cycles <= frame_start) return;
    uint64_t frame_len = target_cycles - frame_start;

    for (int y = 0; y < 240; y++) {
        if (hw->ppu) {
            if (y == 0 && (hw->ppu->st.mask & 0x18u)) {
                hw->ppu->st.v = hw->ppu->st.t;
            }
            suprmrio_ppu_render_scanline(hw->ppu, y);
        }
        uint64_t slice_end = frame_start + ((uint64_t)(y + 1) * frame_len) / 262u;
        if (slice_end > target_cycles) slice_end = target_cycles;
        game_m6502_run(cpu, slice_end);
        if (cpu->stop || cpu->missing_hit) return;
    }

    /* Post-render scanline 240 */
    game_m6502_run(cpu, frame_start + (241u * frame_len) / 262u);
    if (cpu->stop || cpu->missing_hit) return;

    /* VBlank start (scanline 241) */
    if (hw->ppu) {
        hw->ppu->st.status |= 0x80u;
        if (hw->ppu->st.ctrl & 0x80u) {
            m6502_set_nmi(cpu, 1);
            hw->ppu->nmi_count++;
        }
    }
    game_m6502_run(cpu, frame_start + (261u * frame_len) / 262u);
    if (cpu->stop || cpu->missing_hit) return;

    /* Pre-render scanline 261 */
    if (hw->ppu) {
        hw->ppu->st.status &= (uint8_t)~0xE0u;
    }
    m6502_set_nmi(cpu, 0);
    game_m6502_run(cpu, target_cycles);
    hw->state.frame_count++;
}

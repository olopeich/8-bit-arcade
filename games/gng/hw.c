#include "hw.h"
#include "audio.h"

#include <string.h>

void gng_hw_reset(GngHW *hw, M6809CPU *cpu, const uint8_t (*rom_banks)[0x2000]) {
    memset(&hw->state, 0, sizeof(hw->state));
    hw->rom_banks = rom_banks;
    hw->system_in = 0xFFu;
    hw->p1_in     = 0xFFu;
    hw->p2_in     = 0xFFu;

    /* MAME gng.cpp:559-569 initial grayscale POST palette pattern */
    for (int i = 0; i < 256; i += 4) {
        hw->state.palette_base[i + 0] = 0x00u; hw->state.palette_ext[i + 0] = 0x00u;
        hw->state.palette_base[i + 1] = 0x55u; hw->state.palette_ext[i + 1] = 0x55u;
        hw->state.palette_base[i + 2] = 0xAAu; hw->state.palette_ext[i + 2] = 0xAAu;
        hw->state.palette_base[i + 3] = 0xFFu; hw->state.palette_ext[i + 3] = 0xFFu;
    }

    hw->state.rom_bank = 0u;
    hw->state.flip_screen = 0u;
    if (cpu && rom_banks) {
        cpu->rom_bank = 0u;
        memcpy(&cpu->mem[0x4000], rom_banks[0], 0x2000);
    }
}

void gng_hw_attach(M6809CPU *cpu, GngHW *hw) {
    cpu->hw_ctx     = hw;
    cpu->hw_read    = gng_hw_read;
    cpu->hw_write   = gng_hw_write;
    cpu->bank_start = 0x4000u;
    cpu->bank_end   = 0x6000u;
    cpu->rom_bank   = hw->state.rom_bank;

    /* 0x0000..0x2FFF: main RAM, spriteram (1E00), fg VRAM (2000), bg VRAM (2800) */
    m6809_map_pages(cpu, 0x00, 0x2F, M6809_PAGE_RAM, M6809_PAGE_RAM);
    /* 0x3000..0x3FFF: MMIO */
    m6809_map_pages(cpu, 0x30, 0x3F, M6809_PAGE_HW, M6809_PAGE_HW);
    /* 0x4000..0xFFFF: banked (4000-5FFF) + fixed (6000-FFFF) ROM */
    m6809_map_pages(cpu, 0x40, 0xFF, M6809_PAGE_ROM, M6809_PAGE_ROM);
}

uint8_t gng_hw_read(M6809CPU *c, uint16_t addr) {
    GngHW *hw = (GngHW *)c->hw_ctx;
    switch (addr) {
        case 0x3000u: return hw->system_in;
        case 0x3001u: return hw->p1_in;
        case 0x3002u: return hw->p2_in;
        case 0x3003u: return hw->dsw1;
        case 0x3004u: return hw->dsw2;
        default:      return 0xFFu;
    }
}

void gng_hw_write(M6809CPU *c, uint16_t addr, uint8_t val) {
    GngHW *hw = (GngHW *)c->hw_ctx;

    if (addr >= 0x3800u && addr <= 0x38FFu) {
        hw->state.palette_ext[addr & 0xFFu] = val;
        return;
    }
    if (addr >= 0x3900u && addr <= 0x39FFu) {
        hw->state.palette_base[addr & 0xFFu] = val;
        return;
    }
    if (addr == 0x3A00u) {
        hw->state.sound_latch = val;
        hw->state.sound_cmd_count++;
        if (hw->audio) {
            gng_audio_latch_w((GngAudio *)hw->audio, c->cycles, val);
        }
        return;
    }
    if (addr == 0x3B08u || addr == 0x3B09u) {
        hw->state.scrollx[addr & 1u] = val;
        return;
    }
    if (addr == 0x3B0Au || addr == 0x3B0Bu) {
        hw->state.scrolly[addr & 1u] = val;
        return;
    }
    if (addr == 0x3C00u) {
        /* Sprite DMA latch: copy 0x1E00..0x1FFF to buffered sprite RAM */
        memcpy(hw->state.spriteram_buf, &c->mem[0x1E00], 0x200);
        hw->state.sprite_dma_count++;
        return;
    }
    if (addr >= 0x3D00u && addr <= 0x3D07u) {
        uint8_t bit = (uint8_t)(addr & 7u);
        uint8_t mask = (uint8_t)(1u << bit);
        if (val & 1u) {
            hw->state.mainlatch |= mask;
        } else {
            hw->state.mainlatch &= (uint8_t)~mask;
        }
        if (bit == 0u) {
            /* Q0 inverted -> flip_screen_set */
            hw->state.flip_screen = (uint8_t)((val & 1u) == 0u ? 1u : 0u);
        } else if (bit == 1u) {
            /* Q1 inverted -> audiocpu RESET + ym_reset_w */
            if (hw->audio) {
                gng_audio_reset_line((GngAudio *)hw->audio, c->cycles, (val & 1u) == 0u);
            }
        }
        return;
    }
    if (addr == 0x3E00u) {
        uint8_t b = (val == 4u) ? 4u : (uint8_t)(val & 3u);
        if (b != hw->state.rom_bank) {
            hw->state.rom_bank = b;
            c->rom_bank = b;
            if (hw->rom_banks) {
                memcpy(&c->mem[0x4000], hw->rom_banks[b], 0x2000);
            }
            hw->state.bank_switches++;
        }
        return;
    }
}

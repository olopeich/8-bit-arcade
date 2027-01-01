#include "hw.h"
#include "z80_gen.h"

#include <stdio.h>
#include <string.h>

/* Decrypted Kabuki data-space ROMs (clean-room decode on load) */
static uint8_t g_fixed_data[0x8000];
static uint8_t g_bank_data[PANG_ROM_BANKS][PANG_ROM_BANK_SIZE];

static int kabuki_bitswap1(int src, uint32_t key, int select) {
    if (select & (1 << ((key >> 0) & 7u)))
        src = (src & 0xFC) | ((src & 0x01) << 1) | ((src & 0x02) >> 1);
    if (select & (1 << ((key >> 4) & 7u)))
        src = (src & 0xF3) | ((src & 0x04) << 1) | ((src & 0x08) >> 1);
    if (select & (1 << ((key >> 8) & 7u)))
        src = (src & 0xCF) | ((src & 0x10) << 1) | ((src & 0x20) >> 1);
    if (select & (1 << ((key >> 12) & 7u)))
        src = (src & 0x3F) | ((src & 0x40) << 1) | ((src & 0x80) >> 1);
    return src;
}

static int kabuki_bitswap2(int src, uint32_t key, int select) {
    if (select & (1 << ((key >> 12) & 7u)))
        src = (src & 0xFC) | ((src & 0x01) << 1) | ((src & 0x02) >> 1);
    if (select & (1 << ((key >> 8) & 7u)))
        src = (src & 0xF3) | ((src & 0x04) << 1) | ((src & 0x08) >> 1);
    if (select & (1 << ((key >> 4) & 7u)))
        src = (src & 0xCF) | ((src & 0x10) << 1) | ((src & 0x20) >> 1);
    if (select & (1 << ((key >> 0) & 7u)))
        src = (src & 0x3F) | ((src & 0x40) << 1) | ((src & 0x80) >> 1);
    return src;
}

static uint8_t kabuki_bytedecode(uint8_t src_b, uint32_t swap_key1, uint32_t swap_key2,
                                 uint8_t xor_key, int select) {
    int src = (int)src_b;
    src = kabuki_bitswap1(src, swap_key1 & 0xFFFFu, select & 0xFF);
    src = ((src & 0x7F) << 1) | ((src & 0x80) >> 7);
    src = kabuki_bitswap2(src, (swap_key1 >> 16) & 0xFFFFu, select & 0xFF);
    src ^= (int)xor_key;
    src = ((src & 0x7F) << 1) | ((src & 0x80) >> 7);
    src = kabuki_bitswap2(src, swap_key2 & 0xFFFFu, (select >> 8) & 0xFF);
    src = ((src & 0x7F) << 1) | ((src & 0x80) >> 7);
    src = kabuki_bitswap1(src, (swap_key2 >> 16) & 0xFFFFu, (select >> 8) & 0xFF);
    return (uint8_t)(src & 0xFF);
}

static void kabuki_decode_data(const uint8_t *src, uint8_t *dst, int base_addr, int length) {
    const uint32_t swap_key1 = 0x01234567u;
    const uint32_t swap_key2 = 0x76543210u;
    const int      addr_key  = 0x6548;
    const uint8_t  xor_key   = 0x24u;

    for (int a = 0; a < length; a++) {
        int select = (((a + base_addr) ^ 0x1FC0) + addr_key + 1) & 0xFFFF;
        dst[a] = kabuki_bytedecode(src[a], swap_key1, swap_key2, xor_key, select);
    }
}

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open ROM: %s\n", path);
        return 0;
    }
    size_t got = fread(dst, 1, size, fp);
    fclose(fp);
    if (got != size) {
        fprintf(stderr, "[ERROR] Unexpected size in %s: %zu != %zu\n", path, got, size);
        return 0;
    }
    return 1;
}

int pang_hw_load_roms(const char *rom_dir) {
    uint8_t raw_fixed[0x8000];
    uint8_t raw_banks[0x20000];

    if (!load_exact(rom_dir, "pwe_06.11h", raw_fixed, sizeof(raw_fixed))) return 0;
    if (!load_exact(rom_dir, "pwe_07.13h", raw_banks, sizeof(raw_banks))) return 0;

    kabuki_decode_data(raw_fixed, g_fixed_data, 0x0000, 0x8000);
    for (int b = 0; b < PANG_ROM_BANKS; b++) {
        kabuki_decode_data(&raw_banks[b * PANG_ROM_BANK_SIZE], g_bank_data[b], 0x8000, (int)PANG_ROM_BANK_SIZE);
    }
    return 1;
}

const uint8_t *pang_hw_fixed_data(void) {
    return g_fixed_data;
}

void pang_hw_init(PangHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->in0 = 0xFFu;
    hw->in1 = 0xFFu;
    hw->in2 = 0xFFu;
    eeprom93c46_init(&hw->eeprom);
}

void pang_hw_sync_bank(Z80CPU *cpu, const PangHW *hw) {
    uint8_t b = (uint8_t)(hw->rom_bank & 0x0Fu);
    cpu->rom_bank = b;
    if (b < PANG_ROM_BANKS) {
        memcpy(&cpu->mem[0x8000], g_bank_data[b], PANG_ROM_BANK_SIZE);
    } else {
        memset(&cpu->mem[0x8000], 0x00, PANG_ROM_BANK_SIZE);
    }
}

static uint8_t pang_mem_r(Z80CPU *cpu, uint16_t addr) {
    const PangHW *hw = (const PangHW *)cpu->user;
    if (!hw) return 0xFFu;

    if (addr >= 0xC000u && addr <= 0xC7FFu) {
        return hw->paletteram[(hw->pal_bank ? 0x800u : 0u) + (addr - 0xC000u)];
    }
    if (addr >= 0xC800u && addr <= 0xCFFFu) {
        return hw->colorram[addr - 0xC800u];
    }
    if (addr >= 0xD000u && addr <= 0xDFFFu) {
        return hw->video_bank ? hw->objram[addr - 0xD000u] : hw->videoram[addr - 0xD000u];
    }
    return 0xFFu;
}

static void pang_mem_w(Z80CPU *cpu, uint16_t addr, uint8_t val) {
    PangHW *hw = (PangHW *)cpu->user;
    if (!hw) return;

    if (addr >= 0xC000u && addr <= 0xC7FFu) {
        hw->paletteram[(hw->pal_bank ? 0x800u : 0u) + (addr - 0xC000u)] = val;
        return;
    }
    if (addr >= 0xC800u && addr <= 0xCFFFu) {
        hw->colorram[addr - 0xC800u] = val;
        return;
    }
    if (addr >= 0xD000u && addr <= 0xDFFFu) {
        if (hw->video_bank) {
            hw->objram[addr - 0xD000u] = val;
        } else {
            hw->videoram[addr - 0xD000u] = val;
        }
        return;
    }
}

static uint8_t pang_port_r(Z80CPU *cpu, uint16_t port) {
    const PangHW *hw = (const PangHW *)cpu->user;
    if (!hw) return 0xFFu;

    switch (port & 0xFFu) {
        case 0x00u: return hw->in0;
        case 0x01u: return hw->in1;
        case 0x02u: return hw->in2;
        case 0x05u: {
            uint8_t sys0 = 0x7Fu;
            if (hw->service_sw) sys0 &= (uint8_t)~0x02u;
            if (hw->in_vblank)  sys0 &= (uint8_t)~0x08u; /* IP_ACTIVE_LOW vblank */
            if (eeprom93c46_do_r(&hw->eeprom)) sys0 |= 0x80u; /* IP_ACTIVE_HIGH DO */
            return (uint8_t)((sys0 & 0xFEu) | (hw->irq_source & 1u));
        }
        case 0x06u: return 0xFFu; /* 86S105 stub */
        default:    return 0xFFu;
    }
}

static void pang_port_w(Z80CPU *cpu, uint16_t port, uint8_t val) {
    PangHW *hw = (PangHW *)cpu->user;
    if (!hw) return;

    switch (port & 0xFFu) {
        case 0x00u:
            hw->gfxctrl    = val;
            hw->flipscreen = (val & 0x04u) ? 1u : 0u;
            hw->oki_bank   = (uint8_t)((val >> 4) & 1u);
            hw->pal_bank   = (val & 0x20u) ? 1u : 0u;
            if (hw->audio) {
                pang_audio_set_oki_bank(hw->audio, cpu->cycles, hw->oki_bank);
            }
            break;

        case 0x01u:
            break;

        case 0x02u: {
            uint8_t b = (uint8_t)(val & 0x0Fu);
            if (hw->rom_bank != b || cpu->rom_bank != b) {
                hw->rom_bank = b;
                pang_hw_sync_bank(cpu, hw);
                hw->bank_switches++;
            }
            break;
        }

        case 0x03u:
            if (hw->audio) {
                pang_audio_ym_data_w(hw->audio, cpu->cycles, val);
            }
            hw->ym_writes++;
            break;

        case 0x04u:
            if (hw->audio) {
                pang_audio_ym_addr_w(hw->audio, cpu->cycles, val);
            }
            break;

        case 0x05u:
            if (hw->audio) {
                pang_audio_oki_w(hw->audio, cpu->cycles, val);
            }
            hw->oki_writes++;
            break;

        case 0x06u:
            /* 86S105 sprite DMA stub */
            break;

        case 0x07u:
            hw->video_bank = val;
            break;

        case 0x08u:
            eeprom93c46_cs_w(&hw->eeprom, val ? 1u : 0u);
            break;

        case 0x10u:
            eeprom93c46_clk_w(&hw->eeprom, val ? 1u : 0u);
            hw->eeprom_ops++;
            break;

        case 0x18u:
            eeprom93c46_di_w(&hw->eeprom, val & 1u);
            break;

        default:
            break;
    }
}

void pang_hw_attach(Z80CPU *cpu, PangHW *hw) {
    cpu->user       = hw;
    cpu->hw_read    = pang_mem_r;
    cpu->hw_write   = pang_mem_w;
    cpu->port_read  = pang_port_r;
    cpu->port_write = pang_port_w;
    cpu->ram_exec   = NULL;

    cpu->bank_start = 0x8000u;
    cpu->bank_end   = 0xC000u;
    memcpy(&cpu->mem[0x0000], g_fixed_data, sizeof(g_fixed_data));
    pang_hw_sync_bank(cpu, hw);

    z80_set_pages(cpu, 0x0000u, 0xBFFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0xC000u, 0xDFFFu, Z80_PAGE_HW);
    z80_set_pages(cpu, 0xE000u, 0xFFFFu, Z80_PAGE_RAM);
}

void pang_hw_step_frame(Z80CPU *cpu, PangHW *hw, uint64_t target_cycles) {
    uint64_t start = cpu->cycles;
    uint64_t span  = (target_cycles > start) ? (target_cycles - start) : PANG_CYCLES_PER_FRAME;
    uint64_t cyc_per_line = span / (uint64_t)PANG_SCANLINES;
    if (cyc_per_line == 0u) cyc_per_line = 1u;

    for (int line = 0; line < PANG_SCANLINES; line++) {
        if (line == 0) {
            hw->in_vblank  = 0u;
            hw->irq_source = 0u;
            cpu->irq_pending = 1u;
            hw->main_irqs++;
        } else if (line == PANG_VBLANK_LINE) {
            hw->in_vblank  = 1u;
            hw->irq_source = 1u;
            cpu->irq_pending = 1u;
            hw->main_irqs++;
        }

        uint64_t line_target = (line == PANG_SCANLINES - 1)
            ? target_cycles
            : (start + (uint64_t)(line + 1) * cyc_per_line);

        game_z80_run(cpu, line_target);
        if (cpu->missing_hit) {
            break;
        }
        if (cpu->cycles < line_target) {
            cpu->cycles = line_target;
        }
    }

    if (hw->audio) {
        pang_audio_catchup_ctx(hw->audio, cpu->cycles);
    }
}

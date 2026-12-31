#include "hw.h"

#include <stdio.h>
#include <string.h>

extern const uint8_t z80_parity[256];

static int main_ram_exec(Z80CPU *c, uint16_t pc) {
    if (pc == 0x7FFFu) {
        /* 2-byte instruction crossing 0x7FFF (fixed ROM) -> 0x8000 (banked ROM): E6 nn = AND A, nn */
        uint8_t imm = rt_r8(c, 0x8000u);
        uint8_t res = (uint8_t)(REG_A & imm);
        REG_A = res;
        REG_F = (uint8_t)((res & (FLAG_S | FLAG_Y | FLAG_X)) |
                          (res == 0u ? FLAG_Z : 0u) |
                          FLAG_H | z80_parity[res]);
        z80_inc_r(c, 1u);
        c->cycles += 7u;
        c->pc = 0x8001u;
        return 1;
    }
    return 0;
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

static inline uint32_t decode_rgbx444_be(uint8_t hi, uint8_t lo) {
    uint32_t r = ((uint32_t)(hi >> 4) & 0x0Fu) * 17u;
    uint32_t g = ((uint32_t)(hi & 0x0Fu)) * 17u;
    uint32_t b = ((uint32_t)(lo >> 4) & 0x0Fu) * 17u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

void bublbobl_hw_update_palette(BublboblHW *hw) {
    for (int i = 0; i < 256; i++) {
        hw->palette[i] = decode_rgbx444_be(hw->paletteram[i * 2], hw->paletteram[i * 2 + 1]);
    }
}

static void apply_bankswitch(BublboblHW *hw, Z80CPU *main_cpu, uint8_t data) {
    hw->bank_reg = data;
    hw->bank_writes++;

    uint8_t bank = (uint8_t)((data ^ 4u) & 7u);
    main_cpu->rom_bank = bank;
    if (bank < 4u) {
        memcpy(&main_cpu->mem[0x8000], hw->main_banks[bank], 0x4000);
    } else {
        memset(&main_cpu->mem[0x8000], 0xFF, 0x4000);
    }

    /* bit 4: /SBRES (subcpu Z80 reset, active low) */
    uint8_t sub_rst = (data & 0x10u) ? 0u : 1u;
    if (sub_rst && !hw->sub_in_reset) {
        uint64_t cur = hw->sub_cpu.cycles;
        z80_reset(&hw->sub_cpu);
        hw->sub_cpu.cycles = cur;
        hw->sub_cpu.im = 1u;
        hw->sub_cpu.irq_vec = 0x0038u;
    }
    hw->sub_in_reset = sub_rst;

    /* bit 5: /SEQRES (MCU reset, active low) */
    bublbobl_mcu_set_reset_line(&hw->mcu, (data & 0x20u) ? 0 : 1);

    /* bit 6: /BLACK (video enable, active high in MAME driver) */
    hw->video_enable = (data & 0x40u) ? 1u : 0u;

    /* bit 7: VHINV (flip screen) */
    hw->flip_screen = (data & 0x80u) ? 1u : 0u;
}

static uint8_t main_hw_read(Z80CPU *c, uint16_t addr) {
    BublboblHW *hw = (BublboblHW *)c->user;

    if (addr >= 0xE000u && addr <= 0xF7FFu) {
        return hw->share1[addr - 0xE000u];
    }
    if (addr >= 0xF800u && addr <= 0xF9FFu) {
        return hw->paletteram[addr - 0xF800u];
    }
    if (addr >= 0xFA00u && addr <= 0xFA7Fu) {
        uint8_t sel = (uint8_t)(addr & 3u);
        if (sel == 0u) return bublbobl_audio_main_read_latch(&hw->audio, c->cycles);
        if (sel == 1u) return bublbobl_audio_semaphores_r(&hw->audio, c->cycles);
        return 0xFFu;
    }
    if (addr >= 0xFC00u) {
        return hw->mcu_sharedram[addr - 0xFC00u];
    }
    return 0xFFu;
}

static void main_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    BublboblHW *hw = (BublboblHW *)c->user;

    if (addr >= 0xE000u && addr <= 0xF7FFu) {
        hw->share1[addr - 0xE000u] = val;
        return;
    }
    if (addr >= 0xF800u && addr <= 0xF9FFu) {
        uint16_t off = (uint16_t)(addr - 0xF800u);
        hw->paletteram[off] = val;
        uint16_t idx = (uint16_t)(off >> 1);
        hw->palette[idx] = decode_rgbx444_be(hw->paletteram[idx * 2], hw->paletteram[idx * 2 + 1]);
        return;
    }
    if (addr >= 0xFA00u && addr <= 0xFA7Fu) {
        uint8_t sel = (uint8_t)(addr & 3u);
        if (sel == 0u) {
            bublbobl_audio_main_write_latch(&hw->audio, c->cycles, val);
        } else if (sel == 3u) {
            bublbobl_audio_reset_w(&hw->audio, c->cycles, val ? 1 : 0);
        }
        return;
    }
    if (addr >= 0xFA80u && addr <= 0xFAFFu) {
        /* Watchdog reset */
        return;
    }
    if (addr >= 0xFB00u && addr <= 0xFB3Fu) {
        hw->sub_cpu.nmi_pending = 1u;
        hw->sub_nmis++;
        return;
    }
    if (addr >= 0xFB40u && addr <= 0xFB7Fu) {
        apply_bankswitch(hw, c, val);
        return;
    }
    if (addr >= 0xFC00u) {
        hw->mcu_sharedram[addr - 0xFC00u] = val;
    }
}

static uint8_t sub_hw_read(Z80CPU *c, uint16_t addr) {
    BublboblHW *hw = (BublboblHW *)c->user;
    if (addr >= 0xE000u && addr <= 0xF7FFu) {
        return hw->share1[addr - 0xE000u];
    }
    return 0xFFu;
}

static void sub_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    BublboblHW *hw = (BublboblHW *)c->user;
    if (addr >= 0xE000u && addr <= 0xF7FFu) {
        hw->share1[addr - 0xE000u] = val;
    }
}

static void mcu_trigger_main_irq(void *user) {
    BublboblHW *hw = (BublboblHW *)user;
    if (!hw->main_cpu) return;
    hw->main_cpu->irq_pending = 1u;
    hw->main_irqs++;
    bublbobl_hw_refresh_main_irq_vec(hw, hw->main_cpu);
}

static uint8_t mcu_read_mux_port(void *user, int port_idx) {
    const BublboblHW *hw = (const BublboblHW *)user;
    switch (port_idx & 3) {
        case 0: return hw->dsw0;
        case 1: return hw->dsw1;
        case 2: return hw->in1;
        default: return hw->in2;
    }
}

void bublbobl_hw_refresh_main_irq_vec(BublboblHW *hw, Z80CPU *main_cpu) {
    if (main_cpu->im == 2u) {
        uint16_t tbl_addr = (uint16_t)(((uint16_t)main_cpu->i << 8) | hw->mcu_sharedram[0]);
        uint8_t lo = (tbl_addr < 0x8000u) ? hw->main_fixed[tbl_addr] : rt_r8(main_cpu, tbl_addr);
        uint16_t hi_addr = (uint16_t)(tbl_addr + 1u);
        uint8_t hi = (hi_addr < 0x8000u) ? hw->main_fixed[hi_addr] : rt_r8(main_cpu, hi_addr);
        main_cpu->irq_vec = (uint16_t)((uint16_t)lo | ((uint16_t)hi << 8));
    } else {
        main_cpu->irq_vec = 0x0038u;
    }
}

int bublbobl_hw_load_roms(BublboblHW *hw, const char *rom_dir) {
    memset(hw, 0, sizeof(*hw));
    if (!load_exact(rom_dir, "a78-06-1.51", hw->main_fixed, sizeof(hw->main_fixed))) return 0;
    if (!load_exact(rom_dir, "a78-05-1.52", &hw->main_banks[0][0], sizeof(hw->main_banks))) return 0;
    if (!load_exact(rom_dir, "a78-08.37",   hw->sub_rom, sizeof(hw->sub_rom))) return 0;
    if (!bublbobl_mcu_load_rom(&hw->mcu, rom_dir)) return 0;
    if (!bublbobl_audio_load_roms(&hw->audio, rom_dir)) return 0;
    bublbobl_audio_bind(&hw->audio);
    hw->in0  = 0x03u;
    hw->dsw0 = 0xFEu;
    hw->dsw1 = 0xFFu;
    hw->in1  = 0xFFu;
    hw->in2  = 0xFFu;
    return 1;
}

void bublbobl_hw_attach(BublboblHW *hw, Z80CPU *main_cpu) {
    hw->main_cpu = main_cpu;

    main_cpu->user         = hw;
    main_cpu->hw_read      = main_hw_read;
    main_cpu->hw_write     = main_hw_write;
    main_cpu->port_read    = NULL;
    main_cpu->port_write   = NULL;
    main_cpu->ram_exec     = main_ram_exec;
    main_cpu->missing_path = "faltantes_bublbobl.txt";
    main_cpu->bank_start   = 0x8000u;
    main_cpu->bank_end     = 0xC000u;

    memset(main_cpu->page_flags, Z80_PAGE_HW, sizeof(main_cpu->page_flags));
    z80_set_pages(main_cpu, 0x0000u, 0xBFFFu, Z80_PAGE_ROM);
    z80_set_pages(main_cpu, 0xC000u, 0xDFFFu, Z80_PAGE_RAM);

    hw->sub_cpu.user         = hw;
    hw->sub_cpu.hw_read      = sub_hw_read;
    hw->sub_cpu.hw_write     = sub_hw_write;
    hw->sub_cpu.port_read    = NULL;
    hw->sub_cpu.port_write   = NULL;
    hw->sub_cpu.ram_exec     = NULL;
    hw->sub_cpu.missing_path = "faltantes_bublbobl_sub.txt";

    memset(hw->sub_cpu.page_flags, Z80_PAGE_HW, sizeof(hw->sub_cpu.page_flags));
    z80_set_pages(&hw->sub_cpu, 0x0000u, 0x7FFFu, Z80_PAGE_ROM);

    bublbobl_mcu_attach(&hw->mcu, hw->mcu_sharedram, mcu_trigger_main_irq, mcu_read_mux_port, hw);
    bublbobl_audio_bind(&hw->audio);
}

void bublbobl_hw_reset(BublboblHW *hw, Z80CPU *main_cpu) {
    memset(main_cpu->mem, 0, sizeof(main_cpu->mem));
    memcpy(&main_cpu->mem[0x0000], hw->main_fixed, sizeof(hw->main_fixed));
    z80_reset(main_cpu);
    main_cpu->im = 0u;
    main_cpu->irq_vec = 0x0038u;

    memset(&hw->sub_cpu, 0, sizeof(hw->sub_cpu));
    memcpy(&hw->sub_cpu.mem[0x0000], hw->sub_rom, sizeof(hw->sub_rom));
    z80_reset(&hw->sub_cpu);
    hw->sub_cpu.im = 1u;
    hw->sub_cpu.irq_vec = 0x0038u;

    memset(hw->share1, 0, sizeof(hw->share1));
    memset(hw->paletteram, 0, sizeof(hw->paletteram));
    memset(hw->mcu_sharedram, 0, sizeof(hw->mcu_sharedram));
    bublbobl_hw_update_palette(hw);

    hw->bank_reg = 0u;
    hw->sub_in_reset = 0u;
    hw->video_enable = 0u;
    hw->flip_screen = 0u;
    hw->sub_nmis = 0u;
    hw->sub_irqs = 0u;
    hw->sub_missing = 0u;
    hw->main_irqs = 0u;
    hw->bank_writes = 0u;

    bublbobl_hw_attach(hw, main_cpu);
    bublbobl_mcu_reset(&hw->mcu);
    bublbobl_audio_reset(&hw->audio);
    /* Power-on bankswitch latch = 0x00 (matches MAME MACHINE_RESET bublbobl) */
    apply_bankswitch(hw, main_cpu, 0x00u);
    hw->bank_writes = 0u;
}

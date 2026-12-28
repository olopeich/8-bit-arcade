#include "hw.h"
#include "audio.h"

#include <stdio.h>
#include <string.h>

/* Clean-room Scramble/Hunchback main-board hardware implementation (BSD-3-Clause).
 * Reference specification: MAME src/mame/galaxian/scramble.cpp & scramble_m.cpp.
 */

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

int hunchbks_load_roms(HunchbksHW *hw, const char *rom_dir) {
    static const struct {
        const char *name;
        uint32_t    offset;
    } k_main_roms[8] = {
        { "2c_hb01.bin", 0x0000u },
        { "2e_hb02.bin", 0x0800u },
        { "2f_hb03.bin", 0x2000u },
        { "2h_hb04.bin", 0x2800u },
        { "2j_hb05.bin", 0x4000u },
        { "2l_hb06.bin", 0x4800u },
        { "2m_hb07.bin", 0x6000u },
        { "2p_hb08.bin", 0x6800u },
    };

    memset(hw->main_rom, 0xFF, sizeof(hw->main_rom));
    for (int i = 0; i < 8; i++) {
        if (!load_exact(rom_dir, k_main_roms[i].name, &hw->main_rom[k_main_roms[i].offset], 0x0800u)) {
            return 0;
        }
    }
    if (!load_exact(rom_dir, "5f_hb09.bin", &hw->gfx1[0x0000u], 0x0800u)) return 0;
    if (!load_exact(rom_dir, "5h_hb10.bin", &hw->gfx1[0x0800u], 0x0800u)) return 0;
    if (!load_exact(rom_dir, "6e_prom.bin", hw->prom, sizeof(hw->prom)))  return 0;
    return 1;
}

static uint8_t hw_mem_read(S2650CPU *c, uint16_t addr) {
    HunchbksHW *hw = (HunchbksHW *)c->hw_ctx;
    uint16_t a = addr & 0x1FFFu; /* 0x3xxx, 0x5xxx, 0x7xxx mirror 0x1xxx */

    if (a >= 0x1800u && a < 0x1C00u) {
        return hw->videoram[a - 0x1800u];
    }
    if (a >= 0x1C00u) {
        return hw->work_ram[a - 0x1C00u];
    }
    if (a >= 0x1400u && a < 0x1440u) {
        return hw->attributesram[a - 0x1400u];
    }
    if (a >= 0x1440u && a < 0x1460u) {
        return hw->spriteram[a - 0x1440u];
    }
    if (a >= 0x1460u && a < 0x1480u) {
        return hw->bulletsram[a - 0x1460u];
    }
    if (a >= 0x1480u && a < 0x1500u) {
        return hw->ram_1480[a - 0x1480u];
    }
    if (a >= 0x1500u && a <= 0x1503u) {
        switch (a & 3u) {
            case 0: return hw->in0;
            case 1: return hw->in1;
            case 2: return hw->in2;
            default: return hw->ppi0_ctrl;
        }
    }
    if (a >= 0x1210u && a <= 0x1213u) {
        switch (a & 3u) {
            case 0: return hw->ppi1_a;
            case 1: return hw->ppi1_b;
            case 2: return hw->ppi1_c;
            default: return hw->ppi1_ctrl;
        }
    }
    if (a == 0x1680u || a == 0x1780u) {
        return 0xFFu; /* watchdog reset read */
    }
    return 0xFFu;
}

static void hw_mem_write(S2650CPU *c, uint16_t addr, uint8_t val) {
    /* Ignore writes to ROM pages (0x0000..0x0FFF, 0x2000..0x2FFF, 0x4000..0x4FFF, 0x6000..0x6FFF) */
    if ((addr & 0x1000u) == 0u) {
        return;
    }

    HunchbksHW *hw = (HunchbksHW *)c->hw_ctx;
    uint16_t a = addr & 0x1FFFu; /* 0x3xxx, 0x5xxx, 0x7xxx mirror 0x1xxx */

    if (a >= 0x1800u && a < 0x1C00u) {
        hw->videoram[a - 0x1800u] = val;
        return;
    }
    if (a >= 0x1C00u) {
        hw->work_ram[a - 0x1C00u] = val;
        return;
    }
    if (a >= 0x1400u && a < 0x1440u) {
        hw->attributesram[a - 0x1400u] = val;
        return;
    }
    if (a >= 0x1440u && a < 0x1460u) {
        hw->spriteram[a - 0x1440u] = val;
        return;
    }
    if (a >= 0x1460u && a < 0x1480u) {
        hw->bulletsram[a - 0x1460u] = val;
        return;
    }
    if (a >= 0x1480u && a < 0x1500u) {
        hw->ram_1480[a - 0x1480u] = val;
        return;
    }
    if (a >= 0x1210u && a <= 0x1213u) {
        switch (a & 3u) {
            case 0:
                hw->ppi1_a = val;
                hw->audio_cmds++;
                if (hw->audio) {
                    hunchbks_audio_set_latch(hw->audio, c->cycles, val);
                }
                break;
            case 1:
                hw->ppi1_b = val;
                if (hw->audio) {
                    hunchbks_audio_irq_trigger(hw->audio, c->cycles, val);
                }
                break;
            case 2:
                hw->ppi1_c = val;
                break;
            default:
                /* PPI 8255 control register (do NOT trigger IRQ on 0x1213 writes) */
                hw->ppi1_ctrl = val;
                break;
        }
        return;
    }
    if (a == 0x1503u) {
        hw->ppi0_ctrl = val;
        return;
    }
    if (a == 0x1606u) {
        hw->flip_x = val & 1u;
        return;
    }
    if (a == 0x1607u) {
        hw->flip_y = val & 1u;
        return;
    }
}

static int hw_sense_read(S2650CPU *c) {
    HunchbksHW *hw = (HunchbksHW *)c->hw_ctx;
    return (int)hw->in_vblank;
}

static uint8_t hw_intack(S2650CPU *c) {
    HunchbksHW *hw = (HunchbksHW *)c->hw_ctx;
    s2650_set_irq(c, 0);
    hw->irq_count++;
    return 0x03u; /* hunchbkg_intack */
}

void hunchbks_hw_apply_config(HunchbksHW *hw, const DkongConfig *cfg) {
    /* MAME scramble.cpp:765-804:
     *   IN1 bit 0:    Lives   (1=3, 0=5)
     *   IN1 bit 1:    Coinage (0=A 1/1 B 1/5, 1=A 2/1 B 1/3)
     *   IN2 bits 1..2: Bonus  (00=10000, 01=20000, 10=40000, 11=80000)
     *   IN2 bit 3:    Cabinet (0=Upright, 1=Cocktail)
     */
    uint8_t lives_bit = (cfg && cfg->lives >= 5) ? 0x00u : 0x01u;
    uint8_t coin_bit  = (cfg && cfg->coinage >= 1 && cfg->coinage <= 4) ? 0x02u : 0x00u;
    uint8_t bonus_bits = (cfg && cfg->bonus >= 20000) ? 0x02u : 0x00u;
    uint8_t cab_bit   = (cfg && !cfg->cabinet) ? 0x08u : 0x00u;

    hw->dsw_in1 = (uint8_t)(lives_bit | coin_bit);
    hw->dsw_in2 = (uint8_t)(bonus_bits | cab_bit);
}

void hunchbks_hw_set_inputs(HunchbksHW *hw, const GameInputs *in) {
    uint8_t in0 = 0xFFu;
    uint8_t in1 = (uint8_t)(0xFCu | (hw->dsw_in1 & 0x03u));
    uint8_t in2 = (uint8_t)(0xF1u | (hw->dsw_in2 & 0x0Eu));

    if (in) {
        if (in->button2) in0 &= (uint8_t)~0x02u;
        if (in->jump)    in0 &= (uint8_t)~0x08u;
        if (in->right)   in0 &= (uint8_t)~0x10u;
        if (in->left)    in0 &= (uint8_t)~0x20u;

        /* Rising-edge 3-frame coin pulse on Coin1 (IN0 bit 7) */
        if (in->coin && !hw->coin_prev) {
            hw->coin_pulse = 3u;
        }
        hw->coin_prev = in->coin ? 1u : 0u;
        if (hw->coin_pulse > 0u) {
            in0 &= (uint8_t)~0x80u;
            hw->coin_pulse--;
        }

        if (in->start2) in1 &= (uint8_t)~0x40u;
        if (in->start1) in1 &= (uint8_t)~0x80u;

        if (in->up)   in2 &= (uint8_t)~0x10u;
        if (in->down) in2 &= (uint8_t)~0x40u;
    }

    hw->in0 = in0;
    hw->in1 = in1;
    hw->in2 = in2;
}

void hunchbks_hw_rebind(HunchbksHW *hw, S2650CPU *cpu, const char *missing_path) {
    memcpy(cpu->mem, hw->main_rom, sizeof(hw->main_rom));
    s2650_map_pages(cpu, 0x00u, 0x7Fu, S2650_PAGE_HW, S2650_PAGE_HW);
    s2650_map_pages(cpu, 0x00u, 0x0Fu, S2650_PAGE_ROM, S2650_PAGE_HW);
    s2650_map_pages(cpu, 0x20u, 0x2Fu, S2650_PAGE_ROM, S2650_PAGE_HW);
    s2650_map_pages(cpu, 0x40u, 0x4Fu, S2650_PAGE_ROM, S2650_PAGE_HW);
    s2650_map_pages(cpu, 0x60u, 0x6Fu, S2650_PAGE_ROM, S2650_PAGE_HW);

    cpu->hw_read      = hw_mem_read;
    cpu->hw_write     = hw_mem_write;
    cpu->io_read      = NULL;
    cpu->io_write     = NULL;
    cpu->data_read    = NULL;
    cpu->data_write   = NULL;
    cpu->sense_read   = hw_sense_read;
    cpu->flag_write   = NULL;
    cpu->intack       = hw_intack;
    cpu->hw_ctx       = hw;
    cpu->missing_path = missing_path;
}

void hunchbks_hw_reset(HunchbksHW *hw, S2650CPU *cpu, const DkongConfig *cfg,
                       const char *missing_path) {
    memset(hw->videoram, 0, sizeof(hw->videoram));
    memset(hw->attributesram, 0, sizeof(hw->attributesram));
    memset(hw->spriteram, 0, sizeof(hw->spriteram));
    memset(hw->bulletsram, 0, sizeof(hw->bulletsram));
    memset(hw->ram_1480, 0, sizeof(hw->ram_1480));
    memset(hw->work_ram, 0, sizeof(hw->work_ram));

    hw->flip_x     = 0u;
    hw->flip_y     = 0u;
    hw->in_vblank  = 0u;
    hw->coin_prev  = 0u;
    hw->coin_pulse = 0u;
    hw->ppi0_ctrl  = 0u;
    hw->ppi1_a     = 0u;
    hw->ppi1_b     = 0u;
    hw->ppi1_c     = 0u;
    hw->ppi1_ctrl  = 0u;
    hw->irq_count  = 0u;
    hw->audio_cmds = 0u;

    hunchbks_hw_apply_config(hw, cfg);
    hunchbks_hw_set_inputs(hw, NULL);

    memset(cpu->mem, 0, sizeof(cpu->mem));
    s2650_reset(cpu);
    hunchbks_hw_rebind(hw, cpu, missing_path);
}

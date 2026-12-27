#include "hw.h"
#include "audio.h"

#include <stdio.h>
#include <string.h>

/* Clean-room Century CVS hardware implementation for Hunchback (set 1) (BSD-3-Clause).
 * Reference specification: MAME src/mame/misc/cvs.cpp.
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

static int load_staggered(const char *rom_dir, const char *name, uint8_t *dst_main, size_t base) {
    uint8_t buf[0x1000];
    if (!load_exact(rom_dir, name, buf, sizeof(buf))) {
        return 0;
    }
    for (size_t p = 0; p < 4; p++) {
        memcpy(dst_main + p * 0x2000u + base, buf + p * 0x0400u, 0x0400u);
    }
    return 1;
}

int hunchbak_load_roms(HunchbakHW *hw, const char *rom_dir) {
    memset(hw->main_rom, 0, sizeof(hw->main_rom));
    if (!load_staggered(rom_dir, "hb-gp1.bin", hw->main_rom, 0x0000u)) return 0;
    if (!load_staggered(rom_dir, "hb-gp2.bin", hw->main_rom, 0x0400u)) return 0;
    if (!load_staggered(rom_dir, "hb-gp3.bin", hw->main_rom, 0x0800u)) return 0;
    if (!load_staggered(rom_dir, "hb-gp4.bin", hw->main_rom, 0x0C00u)) return 0;
    if (!load_staggered(rom_dir, "hb-gp5.bin", hw->main_rom, 0x1000u)) return 0;

    if (!load_exact(rom_dir, "6c.sdp1", hw->audio_rom, sizeof(hw->audio_rom))) return 0;
    if (!load_exact(rom_dir, "5b.bin", hw->speech_rom, sizeof(hw->speech_rom))) return 0;
    if (!load_exact(rom_dir, "8a.sp1", hw->speech_data, sizeof(hw->speech_data))) return 0;

    if (!load_exact(rom_dir, "11a.cp1", hw->tiles_rom + 0x0000u, 0x0800u)) return 0;
    if (!load_exact(rom_dir, "10a.cp2", hw->tiles_rom + 0x0800u, 0x0800u)) return 0;
    if (!load_exact(rom_dir, "9a.cp3",  hw->tiles_rom + 0x1000u, 0x0800u)) return 0;

    if (!load_exact(rom_dir, "82s185.10h", hw->color_prom, sizeof(hw->color_prom))) return 0;
    if (!load_exact(rom_dir, "82s123.10k", hw->prom2, sizeof(hw->prom2))) return 0;
    return 1;
}

static uint8_t cvs_hw_read(S2650CPU *c, uint16_t addr) {
    HunchbakHW *hw = (HunchbakHW *)c->hw_ctx;
    uint16_t a = (uint16_t)(addr & 0x1FFFu);

    if (a >= 0x1C00u) {
        return hw->sys_ram[a & 0x03FFu];
    }
    if (a < 0x1400u) {
        return c->mem[addr & S2650_AMSK];
    }

    if (hw->flag_bank == 0u) {
        if (a < 0x1500u) return hw->bullet_ram[a & 0xFFu];
        if (a < 0x1600u) return s2636_read(&hw->s2636[2], (uint8_t)(a & 0xFFu));
        if (a < 0x1700u) return s2636_read(&hw->s2636[1], (uint8_t)(a & 0xFFu));
        if (a < 0x1800u) return s2636_read(&hw->s2636[0], (uint8_t)(a & 0xFFu));
        return hw->color_ram[a & 0x03FFu];
    } else {
        if (a < 0x1500u) return hw->palette_ram[a & 0x0Fu];
        if (a < 0x1600u) return hw->char_ram[(2u * 0x0800u) | 0x0400u | hw->char_ram_page_start | (a & 0xFFu)];
        if (a < 0x1700u) return hw->char_ram[(1u * 0x0800u) | 0x0400u | hw->char_ram_page_start | (a & 0xFFu)];
        if (a < 0x1800u) return hw->char_ram[(0u * 0x0800u) | 0x0400u | hw->char_ram_page_start | (a & 0xFFu)];
        return hw->video_ram[a & 0x03FFu];
    }
}

static void cvs_hw_write(S2650CPU *c, uint16_t addr, uint8_t val) {
    HunchbakHW *hw = (HunchbakHW *)c->hw_ctx;
    uint16_t a = (uint16_t)(addr & 0x1FFFu);

    if (a >= 0x1C00u) {
        hw->sys_ram[a & 0x03FFu] = val;
        return;
    }
    if (a < 0x1400u) {
        return;
    }

    if (hw->flag_bank == 0u) {
        if (a < 0x1500u)      hw->bullet_ram[a & 0xFFu] = val;
        else if (a < 0x1600u) s2636_write(&hw->s2636[2], (uint8_t)(a & 0xFFu), val);
        else if (a < 0x1700u) s2636_write(&hw->s2636[1], (uint8_t)(a & 0xFFu), val);
        else if (a < 0x1800u) s2636_write(&hw->s2636[0], (uint8_t)(a & 0xFFu), val);
        else                  hw->color_ram[a & 0x03FFu] = val;
    } else {
        if (a < 0x1500u)      hw->palette_ram[a & 0x0Fu] = val;
        else if (a < 0x1600u) hw->char_ram[(2u * 0x0800u) | 0x0400u | hw->char_ram_page_start | (a & 0xFFu)] = val;
        else if (a < 0x1700u) hw->char_ram[(1u * 0x0800u) | 0x0400u | hw->char_ram_page_start | (a & 0xFFu)] = val;
        else if (a < 0x1800u) hw->char_ram[(0u * 0x0800u) | 0x0400u | hw->char_ram_page_start | (a & 0xFFu)] = val;
        else                  hw->video_ram[a & 0x03FFu] = val;
    }
}

static uint8_t cvs_io_read(S2650CPU *c, uint8_t port) {
    HunchbakHW *hw = (HunchbakHW *)c->hw_ctx;
    hw->char_bank_mode = (uint8_t)((port >> 4) & 0x03u);
    hw->char_ram_page_start = (uint16_t)(((uint16_t)port << 2) & 0x0300u);

    switch (port & 0x0Fu) {
        case 0x00u: return hw->in0;
        case 0x02u: return hw->in1;
        case 0x03u: return hw->in2;
        case 0x04u: return hw->in3;
        case 0x06u: return hw->dsw3;
        case 0x07u: return hw->dsw2;
        default:    return 0x00u;
    }
}

static void cvs_io_write(S2650CPU *c, uint8_t port, uint8_t val) {
    HunchbakHW *hw = (HunchbakHW *)c->hw_ctx;
    (void)port;
    hw->scroll_reg = (uint8_t)(255u - val);
}

static uint8_t cvs_data_read(S2650CPU *c, uint8_t port) {
    HunchbakHW *hw = (HunchbakHW *)c->hw_ctx;
    if (port == S2650_CTRL_PORT) {
        hw->collision_reads++;
        return hw->collision;
    }
    /* DATA_PORT: collision clear */
    hw->collision = 0u;
    return 0u;
}

static void cvs_data_write(S2650CPU *c, uint8_t port, uint8_t val) {
    HunchbakHW *hw = (HunchbakHW *)c->hw_ctx;
    if (port == S2650_CTRL_PORT) {
        hw->audio_cmds++;
        hunchbak_audio_command_w(c->cycles, val);
    } else {
        hw->video_fx = val;
        hw->stars_on = (uint8_t)(val & 0x01u);
    }
}

static int cvs_sense_read(S2650CPU *c) {
    const HunchbakHW *hw = (const HunchbakHW *)c->hw_ctx;
    return hw->in_vblank ? 1 : 0;
}

static void cvs_flag_write(S2650CPU *c, int state) {
    HunchbakHW *hw = (HunchbakHW *)c->hw_ctx;
    hw->flag_bank = (uint8_t)(state ? 1u : 0u);
}

static uint8_t cvs_intack(S2650CPU *c) {
    HunchbakHW *hw = (HunchbakHW *)c->hw_ctx;
    c->irq_line = 0u;
    hw->irq_count++;
    return 0x03u;
}

void hunchbak_hw_rebind(HunchbakHW *hw, S2650CPU *cpu, const char *missing_path) {
    memcpy(cpu->mem, hw->main_rom, sizeof(hw->main_rom));
    s2650_map_pages(cpu, 0x00u, 0x7Fu, S2650_PAGE_ROM, S2650_PAGE_HW);
    for (uint8_t p = 0x00u; p <= 0x60u; p = (uint8_t)(p + 0x20u)) {
        s2650_map_pages(cpu, (uint8_t)(p + 0x14u), (uint8_t)(p + 0x1Fu),
                        S2650_PAGE_HW, S2650_PAGE_HW);
    }
    cpu->hw_read      = cvs_hw_read;
    cpu->hw_write     = cvs_hw_write;
    cpu->io_read      = cvs_io_read;
    cpu->io_write     = cvs_io_write;
    cpu->data_read    = cvs_data_read;
    cpu->data_write   = cvs_data_write;
    cpu->sense_read   = cvs_sense_read;
    cpu->flag_write   = cvs_flag_write;
    cpu->intack       = cvs_intack;
    cpu->hw_ctx       = hw;
    cpu->missing_path = missing_path;
}

void hunchbak_hw_reset(HunchbakHW *hw, S2650CPU *cpu, const DkongConfig *cfg,
                       const char *missing_path) {
    memset(hw->sys_ram, 0, sizeof(hw->sys_ram));
    memset(hw->video_ram, 0, sizeof(hw->video_ram));
    memset(hw->color_ram, 0, sizeof(hw->color_ram));
    memset(hw->bullet_ram, 0, sizeof(hw->bullet_ram));
    memset(hw->palette_ram, 0, sizeof(hw->palette_ram));
    memset(hw->char_ram, 0, sizeof(hw->char_ram));
    /* Match MAME cvs_state::video_start() */
    for (size_t i = 0; i < 0x1800u; i++) {
        hw->char_ram[i | 0x0400u] = 0xFFu;
    }

    for (int i = 0; i < 3; i++) {
        /* MAME set_offsets(y_offset=-5, x_offset=-26) -> s2636_init(x_offset=-26, y_offset=-5) */
        s2636_init(&hw->s2636[i], -26, -5);
    }

    hw->flag_bank = 0u;
    hw->char_bank_mode = 0u;
    hw->char_ram_page_start = 0u;
    hw->scroll_reg = 0u;
    hw->collision = 0u;
    hw->video_fx = 0u;
    hw->stars_on = 0u;
    hw->stars_scroll = 0u;
    hw->in_vblank = 0u;

    hw->in0 = 0xFFu;
    hw->in1 = 0xFFu;
    hw->in2 = 0xFFu;
    hw->in3 = 0xFFu;
    /* MAME defaults: DSW2 = 0x0C (1C/1C, 1C/2C, 3 lives); DSW3 = 0x0F (Reg ON, len 3, 10k bonus, upright) */
    hw->dsw2 = 0x0Cu;
    hw->dsw3 = 0x0Fu;

    hw->irq_count = 0u;
    hw->audio_cmds = 0u;
    hw->collision_reads = 0u;

    hunchbak_hw_apply_config(hw, cfg);
    hunchbak_hw_rebind(hw, cpu, missing_path);
    s2650_reset(cpu);
}

void hunchbak_hw_apply_config(HunchbakHW *hw, const DkongConfig *cfg) {
    if (!cfg) {
        return;
    }
    uint8_t d2 = (uint8_t)(hw->dsw2 & ~0x10u);
    if (cfg->lives >= 5) {
        d2 |= 0x10u;
    }
    hw->dsw2 = d2;
}

void hunchbak_hw_set_inputs(HunchbakHW *hw, const GameInputs *in) {
    uint8_t p0 = 0xFFu;
    uint8_t p1 = 0xFFu;
    if (in) {
        if (in->start1) p0 &= (uint8_t)~0x01u;
        if (in->start2) p0 &= (uint8_t)~0x02u;
        if (in->coin)   p0 &= (uint8_t)~0x08u; /* COIN1 */
        if (in->jump)   p0 &= (uint8_t)~0x20u; /* BUTTON1 */

        if (in->right)  p1 &= (uint8_t)~0x10u;
        if (in->left)   p1 &= (uint8_t)~0x20u;
    }
    hw->in0 = p0;
    hw->in1 = p1;
}

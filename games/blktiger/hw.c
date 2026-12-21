#include "hw.h"
#include "z80_gen.h"

#include <stdio.h>
#include <string.h>

/* Banked ROM (16 x 16 KB) & 8751 MCU ROM (4 KB) stored outside BlktigerHW
 * so save-state blobs remain compact (~32 KB instead of ~288 KB).
 */
static uint8_t s_banks[BLKTIGER_ROM_BANKS][BLKTIGER_ROM_BANK_SIZE];
static uint8_t s_mcu_rom[0x1000];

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

int blktiger_hw_load_roms(const char *rom_dir) {
    if (!load_exact(rom_dir, "bdu-02a.6e", &s_banks[0][0],  0x10000)) return 0;
    if (!load_exact(rom_dir, "bdu-03a.8e", &s_banks[4][0],  0x10000)) return 0;
    if (!load_exact(rom_dir, "bd-04.9e",   &s_banks[8][0],  0x10000)) return 0;
    if (!load_exact(rom_dir, "bd-05.10e",  &s_banks[12][0], 0x10000)) return 0;
    if (!load_exact(rom_dir, "bd.6k",      s_mcu_rom,       0x01000)) return 0;
    return 1;
}

static uint8_t blktiger_mem_r(Z80CPU *cpu, uint16_t addr) {
    const BlktigerHW *hw = (const BlktigerHW *)cpu->user;
    if (!hw) {
        return 0xFFu;
    }
    if (addr >= 0xC000u && addr <= 0xCFFFu) {
        uint32_t off = ((uint32_t)(hw->scroll_bank & 0x03u) << 12) | (uint32_t)(addr & 0x0FFFu);
        return hw->scrollram[off];
    }
    return 0xFFu;
}

static void blktiger_mem_w(Z80CPU *cpu, uint16_t addr, uint8_t val) {
    BlktigerHW *hw = (BlktigerHW *)cpu->user;
    if (!hw) {
        return;
    }
    if (addr >= 0xC000u && addr <= 0xCFFFu) {
        uint32_t off = ((uint32_t)(hw->scroll_bank & 0x03u) << 12) | (uint32_t)(addr & 0x0FFFu);
        hw->scrollram[off] = val;
    }
}

static uint8_t blktiger_port_r(Z80CPU *cpu, uint16_t port) {
    const BlktigerHW *hw = (const BlktigerHW *)cpu->user;
    if (!hw) {
        return 0xFFu;
    }
    switch (port & 0xFFu) {
        case 0x00u: {
            uint32_t line = (uint32_t)((cpu->cycles / BLKTIGER_CYCLES_PER_LINE) % BLKTIGER_TOTAL_LINES);
            uint8_t vb = (line < 16u || line >= 240u) ? 0x08u : 0x00u;
            /* Bit 2 (0x04) = palette error flag active-low (1 = no error); bit 3 = vblank active-high */
            return (uint8_t)((hw->in0 & ~0x08u) | vb | 0x04u);
        }
        case 0x01u: return hw->in1;
        case 0x02u: return hw->in2;
        case 0x03u: return hw->dsw0;
        case 0x04u: return hw->dsw1;
        case 0x05u: return hw->dsw2;
        case 0x07u: return hw->mcu_latch;
        default:    return 0xFFu;
    }
}

static void blktiger_port_w(Z80CPU *cpu, uint16_t port, uint8_t val) {
    BlktigerHW *hw = (BlktigerHW *)cpu->user;
    if (!hw) {
        return;
    }
    switch (port & 0xFFu) {
        case 0x00u:
            if (hw->audio) {
                blktiger_audio_latch_w(hw->audio, cpu->cycles, val);
            }
            hw->snd_latch_writes++;
            break;
        case 0x01u: {
            uint8_t b = (uint8_t)(val & 0x0Fu);
            hw->rom_bank = b;
            if (cpu->rom_bank != b) {
                cpu->rom_bank = b;
                memcpy(&cpu->mem[0x8000], s_banks[b], BLKTIGER_ROM_BANK_SIZE);
                hw->bank_switches++;
            }
            break;
        }
        case 0x02u:
        case 0x03u:
            /* Palette error clear / coin lockout */
            break;
        case 0x04u:
            hw->video_control = val;
            hw->flip_screen = (val & 0x40u) ? 1u : 0u;
            hw->chon = (val & 0x80u) ? 0u : 1u;
            if (hw->audio) {
                blktiger_audio_reset_line(hw->audio, cpu->cycles, (val & 0x20u) != 0u);
            }
            break;
        case 0x06u:
            memcpy(hw->spr_buf, &cpu->mem[0xFE00], sizeof(hw->spr_buf));
            hw->spr_dma_count++;
            break;
        case 0x07u:
            /* Intel D8751H (bd.6k) returns table byte at 0x0800 + (data & 0x0F) */
            hw->mcu_latch = s_mcu_rom[0x0800u + (val & 0x0Fu)];
            hw->mcu_writes++;
            break;
        case 0x08u:
        case 0x09u:
            hw->scroll_x[port & 1u] = val;
            break;
        case 0x0Au:
        case 0x0Bu:
            hw->scroll_y[port & 1u] = val;
            break;
        case 0x0Cu:
            hw->bgon  = (val & 0x02u) ? 0u : 1u;
            hw->objon = (val & 0x04u) ? 0u : 1u;
            break;
        case 0x0Du:
            hw->scroll_bank = (uint8_t)(val & 0x03u);
            break;
        case 0x0Eu:
            hw->screen_layout = (uint8_t)(val & 0x01u);
            break;
        default:
            break;
    }
}

void blktiger_hw_init(BlktigerHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->in0           = 0xF7u; /* bit 3 = vblank off, all active-low inputs idle (1) */
    hw->in1           = 0xFFu;
    hw->in2           = 0xFFu;
    hw->dsw0          = 0xFFu;
    hw->dsw1          = 0x6Fu; /* 3 lives, Normal diff 5, Demo Sounds On, Continue Yes, Upright */
    hw->dsw2          = 0xFFu;
    hw->rom_bank      = 0u;
    hw->scroll_bank   = 0u;
    hw->screen_layout = 0u;
    hw->chon          = 1u;
    hw->bgon          = 1u;
    hw->objon         = 1u;
    hw->scanline      = 112u;
    hw->next_irq_cyc  = 112u * BLKTIGER_CYCLES_PER_LINE;
}

void blktiger_hw_attach(Z80CPU *cpu, BlktigerHW *hw) {
    cpu->bank_start = 0x8000u;
    cpu->bank_end   = 0xC000u;
    cpu->rom_bank   = (uint8_t)(hw->rom_bank & 0x0Fu);
    memcpy(&cpu->mem[0x8000], s_banks[cpu->rom_bank], BLKTIGER_ROM_BANK_SIZE);

    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0xBFFFu, Z80_PAGE_ROM);
    /* 0xC000..0xCFFF remains Z80_PAGE_HW (paged BG scrollram) */
    z80_set_pages(cpu, 0xD000u, 0xFFFFu, Z80_PAGE_RAM);

    cpu->user       = hw;
    cpu->hw_read    = blktiger_mem_r;
    cpu->hw_write   = blktiger_mem_w;
    cpu->port_read  = blktiger_port_r;
    cpu->port_write = blktiger_port_w;
    cpu->ram_exec   = NULL;
}

/* 2 IM 1 interrupts per frame: scanline 112 and scanline 240 (VBlank). */
void blktiger_hw_step_frame(Z80CPU *cpu, BlktigerHW *hw, uint64_t target_cycles) {
    while (!cpu->stop && cpu->cycles < target_cycles) {
        if (cpu->cycles >= hw->next_irq_cyc) {
            cpu->irq_vec = 0x0038u;
            cpu->irq_pending = 1u;
            hw->main_irqs++;

            if (hw->scanline == 112u) {
                hw->scanline = 240u;
                hw->next_irq_cyc += 128u * BLKTIGER_CYCLES_PER_LINE;
            } else {
                hw->scanline = 112u;
                hw->next_irq_cyc += 134u * BLKTIGER_CYCLES_PER_LINE;
            }
        }

        uint64_t slice_end = (hw->next_irq_cyc < target_cycles) ? hw->next_irq_cyc : target_cycles;
        game_z80_run(cpu, slice_end);
    }
}

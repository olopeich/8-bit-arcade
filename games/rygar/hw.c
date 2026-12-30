#include "hw.h"
#include "z80_gen.h"

#include <stdio.h>
#include <string.h>

/* Banked ROM cpu_5j.bin: 32 KB = 16 banks of 2 KB mapped at 0xF000..0xF7FF */
static uint8_t s_banks[RYGAR_ROM_BANKS][RYGAR_ROM_BANK_SIZE];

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

int rygar_hw_load_roms(const char *rom_dir) {
    memset(s_banks, 0, sizeof(s_banks));
    return load_exact(rom_dir, "cpu_5j.bin", &s_banks[0][0], RYGAR_ROM_BANKS * RYGAR_ROM_BANK_SIZE);
}

static uint8_t rygar_mem_r(Z80CPU *cpu, uint16_t addr) {
    const RygarHW *hw = (const RygarHW *)cpu->user;
    if (!hw) {
        return 0x00u;
    }
    switch (addr) {
        case 0xF800u: return hw->joy1;
        case 0xF801u: return hw->buttons1;
        case 0xF802u: return hw->joy2;
        case 0xF803u: return hw->buttons2;
        case 0xF804u: return hw->sys0;
        case 0xF805u: return hw->sys1;
        case 0xF806u: return (uint8_t)(hw->dswa & 0x0Fu);
        case 0xF807u: return (uint8_t)((hw->dswa >> 4) & 0x0Fu);
        case 0xF808u: return (uint8_t)(hw->dswb & 0x0Fu);
        case 0xF809u: return (uint8_t)((hw->dswb >> 4) & 0x0Fu);
        case 0xF80Fu: return hw->sys2;
        default:      return 0x00u;
    }
}

static void rygar_mem_w(Z80CPU *cpu, uint16_t addr, uint8_t val) {
    RygarHW *hw = (RygarHW *)cpu->user;
    if (!hw) {
        return;
    }
    switch (addr) {
        case 0xF800u:
        case 0xF801u:
        case 0xF802u:
            hw->fgscroll[addr - 0xF800u] = val;
            break;
        case 0xF803u:
        case 0xF804u:
        case 0xF805u:
            hw->bgscroll[addr - 0xF803u] = val;
            break;
        case 0xF806u:
            if (hw->audio) {
                rygar_audio_latch_w(hw->audio, cpu->cycles, val);
            }
            hw->snd_latch_writes++;
            break;
        case 0xF807u:
            hw->flip_screen = (uint8_t)(val & 1u);
            break;
        case 0xF808u: {
            uint8_t b = (uint8_t)((val >> 3) & 0x0Fu);
            hw->rom_bank = b;
            if (cpu->rom_bank != b) {
                cpu->rom_bank = b;
                memcpy(&cpu->mem[0xF000], s_banks[b], RYGAR_ROM_BANK_SIZE);
                hw->bank_switches++;
            }
            break;
        }
        case 0xF80Bu:
            hw->watchdog_resets++;
            break;
        default:
            break;
    }
}

void rygar_hw_init(RygarHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->dswa = 0x40u; /* Upright, 3 lives, 1C/1C */
    hw->dswb = 0x80u; /* Continue Yes, Normal, 50k/200k/500k */
}

void rygar_hw_attach(Z80CPU *cpu, RygarHW *hw) {
    cpu->bank_start = 0xF000u;
    cpu->bank_end   = 0xF800u;
    cpu->rom_bank   = (uint8_t)(hw->rom_bank & 0x0Fu);
    memcpy(&cpu->mem[0xF000], s_banks[cpu->rom_bank], RYGAR_ROM_BANK_SIZE);

    /* MAME tecmo.cpp rygar_map */
    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0xBFFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0xC000u, 0xEFFFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0xF000u, 0xF7FFu, Z80_PAGE_ROM);

    cpu->user       = hw;
    cpu->hw_read    = rygar_mem_r;
    cpu->hw_write   = rygar_mem_w;
    cpu->port_read  = NULL;
    cpu->port_write = NULL;
    cpu->ram_exec   = NULL;
}

void rygar_hw_step_frame(Z80CPU *cpu, RygarHW *hw, uint64_t target_cycles) {
    uint64_t frame_start = (target_cycles > RYGAR_CYCLES_PER_FRAME)
                               ? (target_cycles - RYGAR_CYCLES_PER_FRAME)
                               : 0u;

    for (uint32_t line = 0u; line < RYGAR_TOTAL_LINES && !cpu->stop; line++) {
        uint64_t line_end = frame_start + (uint64_t)(line + 1u) * RYGAR_CYCLES_PER_LINE;
        if (line_end > target_cycles) {
            line_end = target_cycles;
        }

        if (line >= RYGAR_VIS_Y_START && line < RYGAR_VIS_Y_END) {
            uint32_t y = line - RYGAR_VIS_Y_START;
            hw->line_fg_sx[y] = (uint16_t)(hw->fgscroll[0] | ((uint16_t)hw->fgscroll[1] << 8));
            hw->line_fg_sy[y] = hw->fgscroll[2];
            hw->line_bg_sx[y] = (uint16_t)(hw->bgscroll[0] | ((uint16_t)hw->bgscroll[1] << 8));
            hw->line_bg_sy[y] = hw->bgscroll[2];
        }

        if (line == RYGAR_VBLANK_LINE) {
            cpu->irq_vec = 0x0038u;
            cpu->irq_pending = 1u;
            hw->main_irqs++;
        }

        if (cpu->cycles < line_end) {
            game_z80_run(cpu, line_end);
        }
    }
}

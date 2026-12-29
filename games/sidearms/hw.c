#include "hw.h"
#include "z80_gen.h"

#include <stdio.h>
#include <string.h>

/* Banked ROM (4 x 16 KB populated in banks 0..3, banks 4..7 zeroed) */
static uint8_t s_banks[SIDEARMS_ROM_BANKS][SIDEARMS_ROM_BANK_SIZE];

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

int sidearms_hw_load_roms(const char *rom_dir) {
    memset(s_banks, 0, sizeof(s_banks));
    if (!load_exact(rom_dir, "a_14e.rom", &s_banks[0][0], 0x8000)) return 0; /* banks 0+1 */
    if (!load_exact(rom_dir, "a_12e.rom", &s_banks[2][0], 0x8000)) return 0; /* banks 2+3 */
    return 1;
}

static uint8_t sidearms_mem_r(Z80CPU *cpu, uint16_t addr) {
    const SidearmsHW *hw = (const SidearmsHW *)cpu->user;
    if (!hw) {
        return 0xFFu;
    }
    switch (addr) {
        case 0xC800u: {
            uint32_t line = (uint32_t)((cpu->cycles / SIDEARMS_CYCLES_PER_LINE) % SIDEARMS_TOTAL_LINES);
            uint8_t vb = (line < 16u || line >= 240u) ? 0x08u : 0x00u;
            /* Bit 2 (0x04) = palette error flag active-low (1 = no error); bit 3 = vblank active-high */
            return (uint8_t)((hw->in0 & ~0x08u) | vb | 0x04u);
        }
        case 0xC801u: return hw->in1;
        case 0xC802u: return hw->in2;
        case 0xC803u: return hw->dsw0;
        case 0xC804u: return hw->dsw1;
        case 0xC805u: return hw->dsw2;
        default:      return 0xFFu;
    }
}

static void sidearms_mem_w(Z80CPU *cpu, uint16_t addr, uint8_t val) {
    SidearmsHW *hw = (SidearmsHW *)cpu->user;
    if (!hw) {
        return;
    }
    if (addr >= 0xC000u && addr <= 0xC7FFu) {
        cpu->mem[addr] = val;
        return;
    }
    switch (addr) {
        case 0xC800u:
            if (hw->audio) {
                sidearms_audio_latch_w(hw->audio, cpu->cycles, val);
            }
            hw->snd_latch_writes++;
            break;
        case 0xC801u: {
            uint8_t b = (uint8_t)(val & 0x07u);
            hw->rom_bank = b;
            if (cpu->rom_bank != b) {
                cpu->rom_bank = b;
                memcpy(&cpu->mem[0x8000], s_banks[b], SIDEARMS_ROM_BANK_SIZE);
                hw->bank_switches++;
            }
            break;
        }
        case 0xC802u:
            memcpy(hw->spr_buf, &cpu->mem[0xF000], sizeof(hw->spr_buf));
            hw->spr_dma_count++;
            break;
        case 0xC804u: {
            /* control_w (MAME sidearms.cpp:251-288) */
            if ((val & 0x10u) && hw->audio) {
                sidearms_audio_pulse_reset(hw->audio, cpu->cycles);
            }
            uint8_t new_star = (val & 0x20u) ? 1u : 0u;
            if (hw->staron != new_star) {
                hw->staron = new_star;
                hw->hflop_74a_n = 1u;
                hw->hcount_191 = 0u;
                hw->vcount_191 = 0u;
            }
            hw->charon = (val & 0x40u) ? 1u : 0u;
            hw->flipon = (val & 0x80u) ? 1u : 0u;
            break;
        }
        case 0xC805u: {
            uint32_t last = hw->hcount_191;
            hw->hcount_191 = (hw->hcount_191 + 1u) & 0x1FFu;
            if (hw->hcount_191 & ~last & 0x100u) {
                hw->hflop_74a_n ^= 1u;
            }
            break;
        }
        case 0xC806u:
            hw->vcount_191 = (hw->vcount_191 + 1u) & 0xFFu;
            break;
        case 0xC808u:
        case 0xC809u:
            hw->bg_scrollx[addr & 1u] = val;
            break;
        case 0xC80Au:
        case 0xC80Bu:
            hw->bg_scrolly[addr & 1u] = val;
            break;
        case 0xC80Cu:
            hw->bgon  = (val & 0x01u) ? 1u : 0u;
            hw->objon = (val & 0x02u) ? 1u : 0u;
            break;
        default:
            break;
    }
}

void sidearms_hw_init(SidearmsHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->in0          = 0xF7u; /* bit 3 = vblank off, active-low inputs idle (1) */
    hw->in1          = 0xFFu;
    hw->in2          = 0xFFu;
    hw->dsw0         = 0xFCu; /* Difficulty 3 (Normal), 3 lives, 100k bonus, Flip/Service off */
    hw->dsw1         = 0xFFu; /* Coin A/B 1C/1C, Continue Yes, Demo Sounds On */
    hw->dsw2         = 0xFFu;
    hw->rom_bank     = 0u;
    hw->hflop_74a_n  = 1u;
    hw->scanline     = 112u;
    hw->next_irq_cyc = 112u * SIDEARMS_CYCLES_PER_LINE;
}

/* Side Arms initializes a 4-byte RAM call trampoline at 0xE0F8..0xE0FB
 * (CD lo hi C9) and invokes it via CALL 0xE0F8 from 0x20D6.
 */
static int sidearms_ram_exec(Z80CPU *c, uint16_t pc) {
    if (pc >= 0xE000u && pc < 0xF000u) {
        uint8_t op = c->mem[pc];
        if (op == 0xCDu) { /* CALL nn */
            uint16_t tgt = (uint16_t)(c->mem[(uint16_t)(pc + 1u)] | ((uint16_t)c->mem[(uint16_t)(pc + 2u)] << 8));
            rt_push16(c, (uint16_t)(pc + 3u));
            c->pc = tgt;
            c->cycles += 17u;
            return 1;
        }
        if (op == 0xC3u) { /* JP nn */
            uint16_t tgt = (uint16_t)(c->mem[(uint16_t)(pc + 1u)] | ((uint16_t)c->mem[(uint16_t)(pc + 2u)] << 8));
            c->pc = tgt;
            c->cycles += 10u;
            return 1;
        }
        if (op == 0xC9u) { /* RET */
            c->pc = rt_pop16(c);
            c->cycles += 10u;
            return 1;
        }
    }
    return 0;
}

void sidearms_hw_attach(Z80CPU *cpu, SidearmsHW *hw) {
    cpu->bank_start = 0x8000u;
    cpu->bank_end   = 0xC000u;
    cpu->rom_bank   = (uint8_t)(hw->rom_bank & 0x07u);
    memcpy(&cpu->mem[0x8000], s_banks[cpu->rom_bank], SIDEARMS_ROM_BANK_SIZE);

    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0xBFFFu, Z80_PAGE_ROM);
    /* 0xC000..0xCFFF remains Z80_PAGE_HW (palette write-only + MMIO) */
    z80_set_pages(cpu, 0xD000u, 0xFFFFu, Z80_PAGE_RAM);

    cpu->user       = hw;
    cpu->hw_read    = sidearms_mem_r;
    cpu->hw_write   = sidearms_mem_w;
    cpu->port_read  = NULL;
    cpu->port_write = NULL;
    cpu->ram_exec   = sidearms_ram_exec;
}

/* 2 IM 1 interrupts per frame: scanline 112 and scanline 240 (every 128 lines). */
void sidearms_hw_step_frame(Z80CPU *cpu, SidearmsHW *hw, uint64_t target_cycles) {
    while (!cpu->stop && cpu->cycles < target_cycles) {
        if (cpu->cycles >= hw->next_irq_cyc) {
            cpu->irq_vec = 0x0038u;
            cpu->irq_pending = 1u;
            hw->main_irqs++;

            if (hw->scanline == 112u) {
                hw->scanline = 240u;
            } else {
                hw->scanline = 112u;
            }
            hw->next_irq_cyc += 128u * SIDEARMS_CYCLES_PER_LINE;
        }

        uint64_t slice_end = (hw->next_irq_cyc < target_cycles) ? hw->next_irq_cyc : target_cycles;
        game_z80_run(cpu, slice_end);
    }
}

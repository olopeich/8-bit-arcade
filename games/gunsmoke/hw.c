#include "hw.h"
#include "z80_gen.h"

#include <stdio.h>
#include <string.h>

/* Banked ROM (4 x 16 KB: gs04.10n = banks 0..1, gs05.12n = banks 2..3) */
static uint8_t s_banks[GUNSMOKE_ROM_BANKS][GUNSMOKE_ROM_BANK_SIZE];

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

int gunsmoke_hw_load_roms(const char *rom_dir) {
    memset(s_banks, 0, sizeof(s_banks));
    if (!load_exact(rom_dir, "gs04.10n", &s_banks[0][0], 0x8000)) return 0; /* banks 0+1 */
    if (!load_exact(rom_dir, "gs05.12n", &s_banks[2][0], 0x8000)) return 0; /* banks 2+3 */
    return 1;
}

static uint8_t gunsmoke_mem_r(Z80CPU *cpu, uint16_t addr) {
    const GunsmokeHW *hw = (const GunsmokeHW *)cpu->user;
    if (!hw) {
        return 0xFFu;
    }
    if (addr >= 0xD800u && addr <= 0xD8FFu) {
        if (addr <= 0xD802u) {
            return cpu->mem[addr];
        }
        return 0xFFu;
    }
    switch (addr) {
        case 0xC000u: {
            uint32_t line = (uint32_t)((cpu->cycles / GUNSMOKE_CYCLES_PER_LINE) % GUNSMOKE_TOTAL_LINES);
            uint8_t vb = (line < 16u || line >= GUNSMOKE_VBLANK_LINE) ? 0x08u : 0x00u;
            return (uint8_t)((hw->sys & ~0x08u) | vb);
        }
        case 0xC001u: return hw->p1;
        case 0xC002u: return hw->p2;
        case 0xC003u: return hw->dsw1;
        case 0xC004u: return hw->dsw2;
        /* protection_r (MAME gunsmoke.cpp:340-360) */
        case 0xC4C9u: return 0xFFu;
        case 0xC4CAu: return 0x00u;
        case 0xC4CBu: return 0x00u;
        default:      return 0xFFu;
    }
}

static void gunsmoke_mem_w(Z80CPU *cpu, uint16_t addr, uint8_t val) {
    GunsmokeHW *hw = (GunsmokeHW *)cpu->user;
    if (!hw) {
        return;
    }
    if (addr >= 0xD800u && addr <= 0xD8FFu) {
        if (addr <= 0xD802u) {
            cpu->mem[addr] = val;
        } else if (addr == 0xD806u) {
            hw->layer       = val;
            hw->sprite3bank = val & 0x07u;
            hw->bgon        = (val & 0x10u) ? 1u : 0u;
            hw->objon       = (val & 0x20u) ? 1u : 0u;
        }
        return;
    }
    switch (addr) {
        case 0xC800u:
            hw->snd_latch_writes++;
            if (hw->audio) {
                gunsmoke_audio_latch_w(hw->audio, cpu->cycles, val);
            }
            break;
        case 0xC804u: {
            hw->control     = val;
            hw->flip_screen = (val & 0x40u) ? 1u : 0u;
            hw->chon        = (val & 0x80u) ? 1u : 0u;
            uint8_t b = (uint8_t)((val >> 2) & 0x03u);
            hw->rom_bank = b;
            if (cpu->rom_bank != b) {
                cpu->rom_bank = b;
                memcpy(&cpu->mem[0x8000], s_banks[b], GUNSMOKE_ROM_BANK_SIZE);
                hw->bank_switches++;
            }
            /* Bit 5 resets sound CPU? Ignored per MAME gunsmoke.cpp:226 */
            break;
        }
        case 0xC806u:
            memcpy(hw->spr_buf, &cpu->mem[0xF000], sizeof(hw->spr_buf));
            hw->spr_dma_count++;
            break;
        default:
            break;
    }
}

void gunsmoke_hw_init(GunsmokeHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->sys              = 0xF7u; /* bit 3 masked with VBlank; active-low inputs idle */
    hw->p1               = 0xFFu;
    hw->p2               = 0xFFu;
    hw->dsw1             = 0xF7u; /* Bonus 30K/100K/100K+, Demo ON, Upright, Normal, Freeze OFF, Service OFF */
    hw->dsw2             = 0xFFu; /* 1C/1C Coin A/B, Continue YES, Demo Sounds ON */
    hw->rom_bank         = 0u;
    hw->next_vblank_cyc  = (uint64_t)GUNSMOKE_VBLANK_LINE * GUNSMOKE_CYCLES_PER_LINE;
    hw->next_snd_irq_cyc = GUNSMOKE_SND_IRQ_PERIOD;
}

/* Gun.Smoke initializes a 4-byte RAM call trampoline at 0xE0F8..0xE0FB
 * (CD lo hi C9) and invokes it via CALL 0xE0F8 from 0x0AAC and 0x1E0C.
 */
static int gunsmoke_ram_exec(Z80CPU *c, uint16_t pc) {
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

void gunsmoke_hw_attach(Z80CPU *cpu, GunsmokeHW *hw) {
    cpu->bank_start = 0x8000u;
    cpu->bank_end   = 0xC000u;
    cpu->rom_bank   = (uint8_t)(hw->rom_bank & 0x03u);
    memcpy(&cpu->mem[0x8000], s_banks[cpu->rom_bank], GUNSMOKE_ROM_BANK_SIZE);

    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0xBFFFu, Z80_PAGE_ROM);
    /* 0xC000..0xCFFF remains Z80_PAGE_HW (inputs, protection, control, latch, sprite DMA) */
    z80_set_pages(cpu, 0xD000u, 0xD7FFu, Z80_PAGE_RAM);
    /* 0xD800..0xD8FF remains Z80_PAGE_HW (scrollx/scrolly + 0xD806 layer_w share page) */
    z80_set_pages(cpu, 0xE000u, 0xFFFFu, Z80_PAGE_RAM);

    cpu->user       = hw;
    cpu->hw_read    = gunsmoke_mem_r;
    cpu->hw_write   = gunsmoke_mem_w;
    cpu->port_read  = NULL;
    cpu->port_write = NULL;
    cpu->ram_exec   = gunsmoke_ram_exec;
}

/* Main Z80 VBlank IM 1 IRQ at scanline 240; Sound Z80 periodic IRQ 4x/frame. */
void gunsmoke_hw_step_frame(Z80CPU *cpu, GunsmokeHW *hw, uint64_t target_cycles) {
    while (!cpu->stop && cpu->cycles < target_cycles) {
        if (cpu->cycles >= hw->next_snd_irq_cyc) {
            if (hw->audio) {
                gunsmoke_audio_irq(hw->audio, cpu->cycles);
            }
            hw->next_snd_irq_cyc += GUNSMOKE_SND_IRQ_PERIOD;
        }
        if (cpu->cycles >= hw->next_vblank_cyc) {
            cpu->irq_vec = 0x0038u;
            cpu->irq_pending = 1u;
            hw->main_irqs++;
            hw->next_vblank_cyc += GUNSMOKE_CYCLES_PER_FRAME;
        }

        uint64_t slice_end = target_cycles;
        if (hw->next_snd_irq_cyc < slice_end) slice_end = hw->next_snd_irq_cyc;
        if (hw->next_vblank_cyc < slice_end)  slice_end = hw->next_vblank_cyc;
        game_z80_run(cpu, slice_end);
    }
}

#include "hw.h"
#include "z80_gen.h"

#include <stdio.h>
#include <string.h>

/* Banked ROM (4 x 16 KB) stored outside TrojanHW so save-state blobs stay compact. */
static uint8_t s_banks[TROJAN_ROM_BANKS][TROJAN_ROM_BANK_SIZE];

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

int trojan_hw_load_roms(const char *rom_dir) {
    if (!load_exact(rom_dir, "tb_06.13n", &s_banks[0][0], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_05.12n", &s_banks[2][0], 0x8000)) return 0;
    return 1;
}

static uint8_t trojan_mem_r(Z80CPU *cpu, uint16_t addr) {
    const TrojanHW *hw = (const TrojanHW *)cpu->user;
    if (!hw) {
        return 0xFFu;
    }
    switch (addr) {
        case 0xF808u: return hw->in_service;
        case 0xF809u: return hw->in_p1;
        case 0xF80Au: return hw->in_p2;
        case 0xF80Bu: return hw->dswb;
        case 0xF80Cu: return hw->dswa;
        default:      return 0xFFu;
    }
}

static void trojan_mem_w(Z80CPU *cpu, uint16_t addr, uint8_t val) {
    TrojanHW *hw = (TrojanHW *)cpu->user;
    if (!hw) {
        return;
    }
    switch (addr) {
        case 0xF800u: hw->scroll_x[0] = val; break;
        case 0xF801u: hw->scroll_x[1] = val; break;
        case 0xF802u: hw->scroll_y[0] = val; break;
        case 0xF803u: hw->scroll_y[1] = val; break;
        case 0xF804u: hw->bg2_scrollx = val; break;
        case 0xF805u: hw->bg2_image   = val; break;
        case 0xF808u: {
            /* Sprite DMA (lwings.cpp:455-470): active only during VBlank (line < 8 || line >= 248) */
            uint64_t rel = (cpu->cycles >= hw->frame_base) ? (cpu->cycles - hw->frame_base) : 0u;
            uint32_t cur_line = (uint32_t)((rel / TROJAN_CYCLES_PER_LINE) % TROJAN_TOTAL_LINES);
            if (cur_line < 8u || cur_line >= 248u) {
                memcpy(hw->spr_buf, &cpu->mem[0xDE00], sizeof(hw->spr_buf));
                hw->spr_dma_count++;
                cpu->cycles += 384u; /* 2 * 0x180 ticks @ 6 MHz = 384 Z80 cycles @ 3 MHz */
            }
            break;
        }
        case 0xF80Cu:
            hw->snd_latch_writes++;
            if (hw->audio) {
                trojan_audio_latch_w(hw->audio, cpu->cycles, val);
            }
            break;
        case 0xF80Du:
            hw->adpcm_latch_writes++;
            if (hw->audio) {
                trojan_audio_latch2_w(hw->audio, cpu->cycles, val);
            }
            break;
        case 0xF80Eu: {
            /* lwings_bankswitch_w (lwings.cpp:424-444):
             *   bit 0: flip_screen (INVERTED!)
             *   bits 1..2: ROM bank (0..3)
             *   bit 3: nmi_mask
             *   bit 5: sound Z80 #1 reset line
             */
            hw->flip_screen = (uint8_t)((~val) & 1u);
            uint8_t new_bank = (uint8_t)((val >> 1) & 0x03u);
            if (new_bank != hw->rom_bank || cpu->rom_bank != new_bank) {
                hw->rom_bank = new_bank;
                cpu->rom_bank = new_bank;
                memcpy(&cpu->mem[0x8000], s_banks[new_bank], TROJAN_ROM_BANK_SIZE);
                hw->bank_switches++;
            }
            hw->nmi_mask = (uint8_t)((val >> 3) & 1u);
            if (hw->audio) {
                trojan_audio_reset_line(hw->audio, cpu->cycles, (val >> 5) & 1u);
            }
            break;
        }
        default:
            break;
    }
}

void trojan_hw_init(TrojanHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->in_service  = 0xFFu;
    hw->in_p1       = 0xFFu;
    hw->in_p2       = 0xFFu;
    hw->dswa        = 0xFFu; /* 1C/1C, 3 lives, Flip Off, Continue Yes */
    hw->dswb        = 0xFCu; /* Upright 1P (0x00), Bonus 30K/60K (0x1C), unused 0xE0 */
    hw->rom_bank    = 0u;
    hw->nmi_mask    = 0u;
    hw->flip_screen = 0u;
    hw->scanline    = 0u;
}

void trojan_hw_attach(Z80CPU *cpu, TrojanHW *hw) {
    cpu->bank_start = 0x8000u;
    cpu->bank_end   = 0xC000u;
    cpu->rom_bank   = (uint8_t)(hw->rom_bank & 0x03u);
    memcpy(&cpu->mem[0x8000], s_banks[cpu->rom_bank], TROJAN_ROM_BANK_SIZE);

    memset(cpu->page_flags, Z80_PAGE_HW, sizeof(cpu->page_flags));
    z80_set_pages(cpu, 0x0000u, 0xBFFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0xC000u, 0xF7FFu, Z80_PAGE_RAM);
    /* 0xF800..0xFFFF remains Z80_PAGE_HW */

    cpu->user       = hw;
    cpu->hw_read    = trojan_mem_r;
    cpu->hw_write   = trojan_mem_w;
    cpu->port_read  = NULL;
    cpu->port_write = NULL;
    cpu->ram_exec   = NULL;
}

/* Scanline scheduler matching MAME lwings.cpp:478-493:
 *   scanline 32, 96, 160, 224 -> Sound Z80 #1 IRQ (4x/frame)
 *   scanline 128              -> Main Z80 IRQ (IM 1, 0x0038)
 *   scanline 248 (if nmi_mask)-> Main Z80 NMI (0x0066)
 */
void trojan_hw_step_frame(Z80CPU *cpu, TrojanHW *hw, uint64_t target_cycles) {
    static const uint32_t k_events[] = { 32u, 96u, 128u, 160u, 224u, 248u, 282u };
    uint64_t frame_base = (target_cycles >= TROJAN_CYCLES_PER_FRAME)
                              ? (target_cycles - TROJAN_CYCLES_PER_FRAME)
                              : 0u;
    hw->frame_base = frame_base;

    for (size_t i = 0; i < sizeof(k_events) / sizeof(k_events[0]); i++) {
        uint32_t ev_line = k_events[i];
        uint64_t seg_end = frame_base + (uint64_t)ev_line * TROJAN_CYCLES_PER_LINE;
        if (seg_end > target_cycles) {
            seg_end = target_cycles;
        }
        if (cpu->cycles < seg_end) {
            game_z80_run(cpu, seg_end);
        }
        if (cpu->stop || cpu->missing_hit) {
            break;
        }
        hw->scanline = (ev_line < TROJAN_TOTAL_LINES) ? ev_line : 0u;
        switch (ev_line) {
            case 32u:
            case 96u:
            case 160u:
            case 224u:
                if (hw->audio) {
                    trojan_audio_trigger_sound_irq(hw->audio, cpu->cycles);
                }
                break;
            case 128u:
                cpu->irq_vec = 0x0038u;
                cpu->irq_pending = 1u;
                hw->main_irqs++;
                break;
            case 248u:
                if (hw->nmi_mask) {
                    cpu->nmi_pending = 1u;
                    hw->main_nmis++;
                }
                break;
            default:
                break;
        }
    }
}

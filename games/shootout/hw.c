#include "hw.h"
#include "m6502_gen.h"

#include <string.h>

/* Exact Shoot Out (DE-0219) timing from MAME shootout.cpp:543-549:
 *   XTAL = 12 MHz, Main DECO 222 = 2.000 MHz (XTAL/6)
 *   Pixel clock = 6 MHz (XTAL/2), HTOTAL = 384, VTOTAL = 262 -> 59.637405 Hz
 *   128 cycles/line -> 33,536 cycles/frame (240 active lines = 30,720 cyc, 22 vblank = 2,816 cyc)
 */
#define SHOOTOUT_ACTIVE_CYCLES 30720u

void shootout_hw_apply_bank(M6502CPU *cpu, ShootoutHW *hw, uint8_t bank) {
    uint8_t b = bank & 0x0Fu;
    hw->cur_bank = b;
    if (hw->banks && b < 3u) {
        memcpy(&cpu->mem[0x4000u], &hw->banks[(size_t)b * 0x4000u], 0x4000u);
    } else {
        memset(&cpu->mem[0x4000u], 0xFF, 0x4000u);
    }
}

static uint8_t shootout_hw_read(M6502CPU *c, uint16_t addr) {
    ShootoutHW *hw = (ShootoutHW *)c->hw_ctx;
    switch (addr) {
        case 0x1000u:
            return hw->dsw1;
        case 0x1001u:
            return hw->p1;
        case 0x1002u:
            return hw->p2;
        case 0x1003u: {
            hw->vblank_polls++;
            int vb = hw->in_vblank;
            if (c->cycles >= hw->frame_start_cyc) {
                uint64_t rel = c->cycles - hw->frame_start_cyc;
                vb = (rel >= SHOOTOUT_ACTIVE_CYCLES) ? 1 : 0;
            }
            /* Bit 6 must stay LOW (0) to allow both coins; bit 7 is active-LOW VBlank */
            return (uint8_t)((hw->dsw2 & 0x3Fu) | (vb ? 0x00u : 0x80u));
        }
        default:
            return c->mem[addr];
    }
}

static void shootout_hw_write(M6502CPU *c, uint16_t addr, uint8_t val) {
    ShootoutHW *hw = (ShootoutHW *)c->hw_ctx;
    switch (addr) {
        case 0x1000u:
            hw->bank_switches++;
            shootout_hw_apply_bank(c, hw, val);
            break;
        case 0x1001u:
            hw->flip_screen = (uint8_t)((~val) & 0x01u);
            break;
        case 0x1002u:
            if (val != hw->ccnt_old_val) {
                hw->ccnt_old_val = val;
                hw->coin_pulses++;
            }
            break;
        case 0x1003u:
            hw->snd_cmds++;
            if (hw->audio) {
                shootout_audio_command_w(hw->audio, c->cycles, val);
            }
            break;
        default:
            c->mem[addr] = val;
            break;
    }
}

void shootout_hw_init(ShootoutHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->p1           = 0xFFu;
    hw->p2           = 0x3Fu; /* P2 joystick/btns active-LOW high; COIN1/2 active-HIGH low */
    hw->dsw1         = 0xBFu; /* Upright, Demo Sounds=On, 1C/1C */
    hw->dsw2         = 0x3Fu; /* 3 lives, 20k/70k bonus, Easy */
    hw->ccnt_old_val = 0x40u;
}

void shootout_hw_attach(M6502CPU *cpu, ShootoutHW *hw) {
    cpu->hw_ctx   = hw;
    cpu->hw_read  = shootout_hw_read;
    cpu->hw_write = shootout_hw_write;

    /* MAME shootout.cpp:323-336 main_map */
    m6502_map_pages(cpu, 0x00u, 0x0Fu, M6502_PAGE_RAM, M6502_PAGE_RAM);
    m6502_map_pages(cpu, 0x10u, 0x10u, M6502_PAGE_HW,  M6502_PAGE_HW);
    m6502_map_pages(cpu, 0x11u, 0x2Fu, M6502_PAGE_RAM, M6502_PAGE_RAM);
    m6502_map_pages(cpu, 0x30u, 0x3Fu, M6502_PAGE_ROM, M6502_PAGE_ROM);
    m6502_map_pages(cpu, 0x40u, 0xFFu, M6502_PAGE_ROM, M6502_PAGE_ROM);
}

void shootout_hw_update_coin_nmi(M6502CPU *cpu, ShootoutHW *hw, int coin_pressed) {
    uint8_t next = coin_pressed ? 1u : 0u;
    if (next != hw->coin_line) {
        hw->coin_line = next;
        m6502_set_nmi(cpu, next);
    }
}

void shootout_hw_run_frame(M6502CPU *cpu, ShootoutHW *hw, uint64_t target_cycles) {
    uint64_t base = cpu->cycles;
    hw->frame_start_cyc = base;

    /* Active display slice */
    hw->in_vblank = 0u;
    uint64_t vb_cyc = base + SHOOTOUT_ACTIVE_CYCLES;
    if (vb_cyc > target_cycles) vb_cyc = target_cycles;
    if (cpu->cycles < vb_cyc) {
        game_m6502_run(cpu, vb_cyc);
        if (cpu->missing_hit || cpu->stop) return;
    }

    /* VBlank slice */
    hw->in_vblank = 1u;
    if (cpu->cycles < target_cycles) {
        game_m6502_run(cpu, target_cycles);
    }

    if (hw->audio) {
        shootout_audio_catchup_ctx(hw->audio, cpu->cycles);
    }
    hw->frame_num++;
}

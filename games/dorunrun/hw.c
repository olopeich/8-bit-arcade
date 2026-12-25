#include "hw.h"
#include "audio.h"
#include "z80_gen.h"
#include "z80_sub_gen.h"

#include <stdio.h>
#include <string.h>

static void propagate_sub_missing(Z80CPU *main_cpu, const Z80CPU *sub_cpu) {
    if (sub_cpu->missing_hit && !main_cpu->missing_hit) {
        main_cpu->missing_hit = 1u;
        main_cpu->missing_key = sub_cpu->missing_key;
        main_cpu->missing_from_key = sub_cpu->missing_from_key;
        main_cpu->missing_pc = sub_cpu->missing_pc;
        main_cpu->missing_from = sub_cpu->missing_from;
        main_cpu->stop = 1u;
        fprintf(stderr, "[SUB-MISSING] PC=0x%04X (from 0x%04X)\n",
                (unsigned)sub_cpu->missing_pc, (unsigned)sub_cpu->missing_from);
    }
}

static void run_sub_until(DorunrunHW *hw, uint64_t target) {
    if (hw->sub_cpu.missing_hit) {
        return;
    }
    if (hw->sub_cpu.cycles < target) {
        dorunrun_sub_z80_run(&hw->sub_cpu, target);
        if (!hw->sub_cpu.missing_hit) {
            hw->sub_cpu.stop = 0u;
        }
    }
}

static uint8_t sub_mmio_r(Z80CPU *c, uint16_t addr) {
    DorunrunHW *hw = (DorunrunHW *)c->user;

    /* 0xE000-0xE7FF: read from main->sub buffer0 */
    if (addr >= 0xE000u && addr <= 0xE7FFu) {
        int off = (int)(addr & 0x0Fu);
        return (off < 9) ? hw->buffer0[off] : 0xFFu;
    }

    /* 0xC000-0xC007 / 0xC080-0xC087: TMS1025 delayed-read input mux + flipscreen latch */
    if ((addr & 0xFF78u) == 0xC000u) {
        hw->tms_reads++;
        uint8_t data = hw->tms_h;
        switch (hw->tms_sel) {
            case 1: data = hw->dsw2;    break;
            case 2: data = hw->dsw1;    break;
            case 3: data = hw->joys;    break;
            case 5: data = hw->buttons; break;
            case 7: data = hw->system;  break;
            case 4:
            case 6: data = 0xFFu;       break;
            default: break;
        }
        if (hw->tms_sel != 0u) {
            hw->tms_h = data;
        }
        hw->flip_screen = (uint8_t)((addr >> 7) & 1u);
        hw->tms_sel = (uint8_t)(addr & 7u);
        return data;
    }

    return 0xFFu;
}

static void sub_mmio_w(Z80CPU *c, uint16_t addr, uint8_t val) {
    DorunrunHW *hw = (DorunrunHW *)c->user;

    /* 0xE000-0xE7FF: write to sub->main buffer1 */
    if (addr >= 0xE000u && addr <= 0xE7FFu) {
        int off = (int)(addr & 0x0Fu);
        if (off < 9) {
            hw->buffer1[off] = val;
        }
        if (hw->sub_wait_reply && off == 8) {
            hw->sub_wait_reply = 0u;
            c->stop = 1u;
        }
        return;
    }

    /* 0xA000 / 0xA400 / 0xA800 / 0xAC00: 4x SN76489A PSG (+ ~32 cycle READY wait) */
    if (addr >= 0xA000u && addr <= 0xAFFFu) {
        int chip = (int)((addr >> 10) & 3u);
        if (hw->audio) {
            dorunrun_audio_write(hw->audio, chip, val, c->cycles);
        }
        c->cycles += 32u;
        return;
    }

    /* 0xC000-0xC007 / 0xC080-0xC087: flipscreen latch */
    if ((addr & 0xFF78u) == 0xC000u) {
        hw->flip_screen = (uint8_t)((addr >> 7) & 1u);
        return;
    }
}

static uint8_t main_mmio_r(Z80CPU *c, uint16_t addr) {
    DorunrunHW *hw = (DorunrunHW *)c->user;
    hw->mmio_reads++;

    /* 0xA000-0xA7FF: main reads from sub->main buffer1 */
    if (addr >= 0xA000u && addr <= 0xA7FFu) {
        hw->handshake_r++;
        int off = (int)(addr & 0x0Fu);
        return (off < 9) ? hw->buffer1[off] : 0xFFu;
    }

    return 0xFFu;
}

static void main_mmio_w(Z80CPU *c, uint16_t addr, uint8_t val) {
    DorunrunHW *hw = (DorunrunHW *)c->user;
    hw->mmio_writes++;

    /* 0xA000-0xA7FF: main writes to main->sub buffer0 */
    if (addr >= 0xA000u && addr <= 0xA7FFu) {
        hw->handshake_w++;
        int off = (int)(addr & 0x0Fu);
        if (off < 9) {
            hw->buffer0[off] = val;
        }
        if (off == 8 && !hw->sub_cpu.missing_hit) {
            /* All 9 bytes of buffer0 written: trigger sub NMI and run until buffer1[8] written. */
            hw->sub_cpu.nmi_pending = 1u;
            hw->sub_wait_reply = 1u;
            uint64_t limit = hw->sub_cpu.cycles + 8192u;
            dorunrun_sub_z80_run(&hw->sub_cpu, limit);
            if (!hw->sub_cpu.missing_hit) {
                hw->sub_cpu.stop = 0u;
            }
            hw->sub_wait_reply = 0u;
        }
        propagate_sub_missing(c, &hw->sub_cpu);
        return;
    }

    /* 0xA800: watchdog reset */
    if (addr == 0xA800u) {
        return;
    }

    /* 0xB800: trigger sub CPU NMI */
    if (addr == 0xB800u) {
        run_sub_until(hw, c->cycles);
        hw->sub_nmi_count++;
        propagate_sub_missing(c, &hw->sub_cpu);
        return;
    }
}

static void main_port_w(Z80CPU *c, uint16_t port, uint8_t val) {
    DorunrunHW *hw = (DorunrunHW *)c->user;
    uint8_t p = (uint8_t)(port & 0xFFu);
    if (p == 0x00u) {
        hw->crtc_addr = val;
    } else if (p == 0x02u && hw->crtc_addr < 18u) {
        hw->crtc_regs[hw->crtc_addr] = val;
    }
}

static uint8_t main_port_r(Z80CPU *c, uint16_t port) {
    (void)c;
    (void)port;
    return 0xFFu;
}

static void attach_sub_callbacks(DorunrunHW *hw) {
    z80_set_pages(&hw->sub_cpu, 0x0000u, 0x3FFFu, Z80_PAGE_ROM);
    z80_set_pages(&hw->sub_cpu, 0x4000u, 0x7FFFu, Z80_PAGE_HW);
    z80_set_pages(&hw->sub_cpu, 0x8000u, 0x87FFu, Z80_PAGE_RAM);
    z80_set_pages(&hw->sub_cpu, 0x8800u, 0xFFFFu, Z80_PAGE_HW);

    hw->sub_cpu.hw_read = sub_mmio_r;
    hw->sub_cpu.hw_write = sub_mmio_w;
    hw->sub_cpu.port_read = NULL;
    hw->sub_cpu.port_write = NULL;
    hw->sub_cpu.ram_exec = NULL;
    hw->sub_cpu.user = hw;
}

void dorunrun_hw_init(DorunrunHW *hw, const uint8_t *sub_rom, const char *missing_path) {
    memset(hw, 0, sizeof(*hw));
    memset(hw->sub_cpu.mem, 0, sizeof(hw->sub_cpu.mem));
    if (sub_rom) {
        memcpy(hw->sub_cpu.mem, sub_rom, 0x4000);
    }
    z80_reset(&hw->sub_cpu);
    hw->sub_cpu.irq_vec = 0x0038u; /* IM 1 */
    hw->sub_cpu.missing_path = missing_path ? missing_path : "faltantes_dorunrun_sub.txt";
    attach_sub_callbacks(hw);

    hw->joys = 0xFFu;
    hw->buttons = 0xFFu;
    hw->system = 0xFFu;
    hw->dsw1 = 0xDFu; /* Easy, Demo ON, Flip OFF, Extra Easy, Upright, Special Given, 3 Lives */
    hw->dsw2 = 0xFFu; /* 1C/1C Coin A & B */
}

void dorunrun_hw_attach(Z80CPU *main_cpu, DorunrunHW *hw) {
    /* MAME dorunrun_map:
     *   0000-1FFF ROM (p1)
     *   2000-37FF Work RAM
     *   3800-39FF Sprite RAM (direct bypass of protection Z80 #3)
     *   3A00-3FFF Unmapped
     *   4000-9FFF ROM (l1, k1, n1)
     *   A000-A7FF Shared latch main<->sub
     *   A800      Watchdog
     *   B000-B3FF Video RAM
     *   B400-B7FF Color RAM
     *   B800      Sub CPU NMI trigger
     */
    z80_set_pages(main_cpu, 0x0000u, 0x1FFFu, Z80_PAGE_ROM);
    z80_set_pages(main_cpu, 0x2000u, 0x39FFu, Z80_PAGE_RAM);
    z80_set_pages(main_cpu, 0x3A00u, 0x3FFFu, Z80_PAGE_HW);
    z80_set_pages(main_cpu, 0x4000u, 0x9FFFu, Z80_PAGE_ROM);
    z80_set_pages(main_cpu, 0xA000u, 0xAFFFu, Z80_PAGE_HW);
    z80_set_pages(main_cpu, 0xB000u, 0xB7FFu, Z80_PAGE_RAM);
    z80_set_pages(main_cpu, 0xB800u, 0xFFFFu, Z80_PAGE_HW);

    main_cpu->hw_read = main_mmio_r;
    main_cpu->hw_write = main_mmio_w;
    main_cpu->port_read = main_port_r;
    main_cpu->port_write = main_port_w;
    main_cpu->ram_exec = NULL;
    main_cpu->user = hw;

    attach_sub_callbacks(hw);
}

void dorunrun_hw_run_frame(Z80CPU *main_cpu, DorunrunHW *hw, uint64_t target_cycles) {
    uint64_t start_cyc = main_cpu->cycles;
    if (target_cycles <= start_cyc) {
        return;
    }
    uint64_t span = target_cycles - start_cyc;
    const int num_sl = 264;

    for (int sl = 0; sl < num_sl; sl++) {
        uint64_t sl_target = start_cyc + ((span * (uint64_t)(sl + 1)) / (uint64_t)num_sl);

        /* MA6 rising edge triggers sub CPU IM 1 IRQ ~8 times/frame (every 32 scanlines) */
        if (sl >= 16 && ((sl - 16) & 31) == 0) {
            hw->sub_cpu.irq_vec = 0x0038u;
            hw->sub_cpu.irq_pending = 1u;
            hw->sub_irq_count++;
        }

        if (main_cpu->cycles < sl_target) {
            game_z80_run(main_cpu, sl_target);
        }
        if (main_cpu->missing_hit || main_cpu->stop) {
            return;
        }
        run_sub_until(hw, sl_target);
        propagate_sub_missing(main_cpu, &hw->sub_cpu);
        if (main_cpu->missing_hit || main_cpu->stop) {
            return;
        }
    }
}

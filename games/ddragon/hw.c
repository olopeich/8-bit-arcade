#include "hw.h"
#include "m6809_gen.h"
#include "m6803_sub_gen.h"

#include <stdio.h>
#include <string.h>

static uint64_t ddragon_real_cycles(const DdragonHW *hw, const M6809CPU *cpu) {
    if (hw->in_oc_slice && hw->overclock > 1u && cpu->cycles > hw->oc_slice_base) {
        return hw->oc_slice_base + (cpu->cycles - hw->oc_slice_base) / (uint64_t)hw->overclock;
    }
    return cpu->cycles;
}

static int scanline_to_vcount(int scanline) {
    /* MAME ddragon.cpp:90-97 */
    int vcount = scanline + 8;
    if (vcount < 0x100) {
        return vcount;
    }
    return (vcount - 0x18) | 0x100;
}

static uint8_t sub_ext_read(void *user, uint16_t addr) {
    DdragonHW *hw = (DdragonHW *)user;
    if (addr == 0x0016u) {
        return hw->state.sub_p6_ddr;
    }
    if (addr == 0x0017u) {
        return hw->state.sub_p6_data;
    }
    if (addr >= 0x0040u && addr <= 0x013Fu) {
        return hw->sub_ram[addr - 0x0040u];
    }
    if (addr >= 0x8000u && addr <= 0x81FFu) {
        return hw->state.comram[addr - 0x8000u];
    }
    if (addr >= 0xC000u) {
        return hw->sub_rom[addr - 0xC000u];
    }
    return 0xFFu;
}

static void sub_ext_write(void *user, uint16_t addr, uint8_t val) {
    DdragonHW *hw = (DdragonHW *)user;
    if (addr == 0x0016u) {
        hw->state.sub_p6_ddr = val;
        return;
    }
    if (addr == 0x0017u) {
        /* MAME ddragon.cpp:347-357 sub_port6_w */
        hw->state.sub_p6_data = val;
        if ((val & 0x01u) == 0u) {
            m6803_set_nmi(&hw->sub_cpu, 0);
        }
        if ((hw->state.sub_port6_prev & 0x02u) == 0u && (val & 0x02u) != 0u) {
            if (hw->main_cpu) {
                m6809_set_irq(hw->main_cpu, 1);
            }
            hw->state.main_irq_count++;
        }
        hw->state.sub_port6_prev = val;
        return;
    }
    if (addr >= 0x0040u && addr <= 0x013Fu) {
        hw->sub_ram[addr - 0x0040u] = val;
        return;
    }
    if (addr >= 0x8000u && addr <= 0x81FFu) {
        hw->state.comram[addr - 0x8000u] = val;
        return;
    }
}

static void sub_attach(DdragonHW *hw) {
    hw->sub_cpu.ext_io_mode = 1u;
    hw->sub_cpu.rom         = NULL;
    hw->sub_cpu.p1_in       = NULL;
    hw->sub_cpu.p1_out      = NULL;
    hw->sub_cpu.p2_in       = NULL;
    hw->sub_cpu.p2_out      = NULL;
    hw->sub_cpu.ext_read    = sub_ext_read;
    hw->sub_cpu.ext_write   = sub_ext_write;
    hw->sub_cpu.user        = hw;
}

static void ddragon_hw_sync_sub(DdragonHW *hw, uint64_t main_cyc) {
    uint64_t target_sub = main_cyc >> 1;
    if (hw->state.sub_reset || hw->state.sub_halt) {
        hw->sub_cpu.cycles = target_sub;
        return;
    }
    if (!hw->sub_cpu.missing_hit && hw->sub_cpu.cycles < target_sub) {
        ddragon_sub_m6803_run(&hw->sub_cpu, target_sub);
        if (hw->sub_cpu.missing_hit) {
            hw->state.sub_miss_count++;
            fprintf(stderr, "[WARN] Double Dragon sub HD63701Y0 missing PC=0x%04X from 0x%04X\n",
                    (unsigned)hw->sub_cpu.missing_pc, (unsigned)hw->sub_cpu.missing_from);
        }
    }
    if (hw->sub_cpu.cycles < target_sub) {
        hw->sub_cpu.cycles = target_sub;
    }
}

static void ddragon_interrupt_ack(DdragonHW *hw, M6809CPU *c, uint8_t offset, uint8_t data) {
    uint64_t real_cyc = ddragon_real_cycles(hw, c);
    switch (offset) {
        case 0: /* 0x380B: NMI ack */
            m6809_set_nmi(c, 0);
            break;
        case 1: /* 0x380C: FIRQ ack */
            m6809_set_firq(c, 0);
            break;
        case 2: /* 0x380D: IRQ ack */
            m6809_set_irq(c, 0);
            break;
        case 3: /* 0x380E: Sound latch + IRQ */
            hw->state.sound_cmd_count++;
            if (hw->audio) {
                ddragon_audio_write_latch(hw->audio, data, real_cyc);
            }
            break;
        case 4: /* 0x380F: Sub CPU NMI */
            ddragon_hw_sync_sub(hw, real_cyc);
            m6803_set_nmi(&hw->sub_cpu, 1);
            hw->state.sub_nmi_count++;
            break;
        default:
            break;
    }
}

static uint8_t ddragon_hw_read(M6809CPU *c, uint16_t addr) {
    DdragonHW *hw = (DdragonHW *)c->hw_ctx;
    if (addr >= 0x2000u && addr <= 0x27FFu) {
        /* comram mirrored 4x: readable only while sub CPU is reset or halted */
        if (!hw->state.sub_reset && !hw->state.sub_halt) {
            return 0xFFu;
        }
        return hw->state.comram[addr & 0x01FFu];
    }
    switch (addr) {
        case 0x3800u: return hw->p1_in;
        case 0x3801u: return hw->p2_in;
        case 0x3802u: {
            uint64_t real_cyc = ddragon_real_cycles(hw, c);
            ddragon_hw_sync_sub(hw, real_cyc);
            uint8_t v = (uint8_t)(hw->extra_in & 0x07u);
            if (hw->state.in_vblank) {
                v |= 0x08u; /* active-HIGH VBlank */
            }
            /* bit 4: active-LOW subcpu_bus_free (0 when suspended, 1 when running) */
            if (!hw->state.sub_reset && !hw->state.sub_halt) {
                v |= 0x10u;
            }
            return v;
        }
        case 0x3803u: return hw->dsw0;
        case 0x3804u: return hw->dsw1;
        case 0x380Bu:
        case 0x380Cu:
        case 0x380Du:
        case 0x380Eu:
        case 0x380Fu:
            ddragon_interrupt_ack(hw, c, (uint8_t)(addr - 0x380Bu), 0xFFu);
            return 0xFFu;
        default:
            return 0xFFu;
    }
}

static void ddragon_hw_write(M6809CPU *c, uint16_t addr, uint8_t val) {
    DdragonHW *hw = (DdragonHW *)c->hw_ctx;
    if (addr >= 0x1000u && addr <= 0x13FFu) {
        c->mem[addr] = val;
        if (hw->video) {
            uint16_t idx = (uint16_t)(addr & 0x01FFu);
            ddragon_video_update_palette(hw->video, idx, c->mem[0x1000u + idx], c->mem[0x1200u + idx]);
        }
        return;
    }
    if (addr >= 0x2000u && addr <= 0x27FFu) {
        /* comram mirrored 4x: writable only while sub CPU is reset or halted */
        if (!hw->state.sub_reset && !hw->state.sub_halt) {
            return;
        }
        hw->state.comram[addr & 0x01FFu] = val;
        return;
    }
    switch (addr) {
        case 0x3808u: {
            uint64_t real_cyc = ddragon_real_cycles(hw, c);
            ddragon_hw_sync_sub(hw, real_cyc);

            hw->state.scrollx_hi  = (uint8_t)(val & 0x01u);
            hw->state.scrolly_hi  = (uint8_t)((val >> 1) & 0x01u);
            hw->state.flip_screen = (uint8_t)((~val >> 2) & 0x01u);

            uint8_t new_reset = (val & 0x08u) ? 0u : 1u;
            uint8_t new_halt  = (val & 0x10u) ? 1u : 0u;
            if (hw->state.sub_reset && !new_reset) {
                uint64_t saved_sub_cyc = real_cyc >> 1;
                m6803_reset(&hw->sub_cpu);
                hw->sub_cpu.cycles = saved_sub_cyc;
            }
            hw->state.sub_reset = new_reset;
            hw->state.sub_halt  = new_halt;

            uint8_t bank = (uint8_t)((val >> 5) & 0x07u);
            if (bank >= 6u) {
                bank %= 6u;
            }
            hw->state.rom_bank = bank;
            if (c->rom_bank != bank) {
                c->rom_bank = bank;
                if (hw->rom_banks) {
                    memcpy(&c->mem[0x4000], hw->rom_banks[bank], 0x4000u);
                }
            }
            return;
        }
        case 0x3809u:
            hw->state.scrollx_lo = val;
            return;
        case 0x380Au:
            hw->state.scrolly_lo = val;
            return;
        case 0x380Bu:
        case 0x380Cu:
        case 0x380Du:
        case 0x380Eu:
        case 0x380Fu:
            ddragon_interrupt_ack(hw, c, (uint8_t)(addr - 0x380Bu), val);
            return;
        default:
            return;
    }
}

void ddragon_hw_init(DdragonHW *hw, M6809CPU *main_cpu,
                     const uint8_t (*rom_banks)[0x4000],
                     const uint8_t *sub_rom,
                     DdragonVideo *video, DdragonAudio *audio) {
    memset(hw, 0, sizeof(*hw));
    hw->main_cpu  = main_cpu;
    hw->rom_banks = rom_banks;
    hw->video     = video;
    hw->audio     = audio;
    hw->p1_in     = 0xFFu;
    hw->p2_in     = 0xFFu;
    hw->extra_in  = 0x07u;
    hw->dsw0      = 0xFFu;
    hw->dsw1      = 0xBFu; /* 3 lives, Medium, Demo Sounds ON, 30k/60k */
    hw->overclock = 1u;
    if (sub_rom) {
        memcpy(hw->sub_rom, sub_rom, sizeof(hw->sub_rom));
    }
    sub_attach(hw);
}

void ddragon_hw_attach(DdragonHW *hw, M6809CPU *main_cpu) {
    hw->main_cpu           = main_cpu;
    main_cpu->bank_start   = 0x4000u;
    main_cpu->bank_end     = 0x8000u;
    main_cpu->hw_read      = ddragon_hw_read;
    main_cpu->hw_write     = ddragon_hw_write;
    main_cpu->ram_exec     = NULL;
    main_cpu->hw_ctx       = hw;

    /* MAME ddragon.cpp:452-477 ddragon_main_map */
    m6809_map_pages(main_cpu, 0x00u, 0x0Fu, M6809_PAGE_RAM, M6809_PAGE_RAM);
    m6809_map_pages(main_cpu, 0x10u, 0x13u, M6809_PAGE_RAM, M6809_PAGE_HW);
    m6809_map_pages(main_cpu, 0x14u, 0x1Fu, M6809_PAGE_RAM, M6809_PAGE_RAM);
    m6809_map_pages(main_cpu, 0x20u, 0x27u, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(main_cpu, 0x28u, 0x37u, M6809_PAGE_RAM, M6809_PAGE_RAM);
    m6809_map_pages(main_cpu, 0x38u, 0x3Fu, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(main_cpu, 0x40u, 0xFFu, M6809_PAGE_ROM, M6809_PAGE_ROM);

    sub_attach(hw);
}

void ddragon_hw_reset(DdragonHW *hw, M6809CPU *main_cpu) {
    memset(&hw->state, 0, sizeof(hw->state));
    memset(hw->sub_ram, 0, sizeof(hw->sub_ram));
    hw->in_oc_slice   = 0u;
    hw->oc_slice_base = 0u;

    /* Start sub CPU in reset until main CPU releases it via 0x3808 bit 3 */
    hw->state.sub_reset = 1u;
    hw->state.sub_halt  = 0u;

    memset(&hw->sub_cpu, 0, sizeof(hw->sub_cpu));
    sub_attach(hw);
    m6803_reset(&hw->sub_cpu);

    ddragon_hw_attach(hw, main_cpu);
}

void ddragon_hw_sync_banks_after_load(DdragonHW *hw, M6809CPU *cpu) {
    uint8_t bank = hw->state.rom_bank;
    if (bank >= 6u) {
        bank %= 6u;
    }
    hw->state.rom_bank = bank;
    cpu->rom_bank = bank;
    if (hw->rom_banks) {
        memcpy(&cpu->mem[0x4000], hw->rom_banks[bank], 0x4000u);
    }
}

void ddragon_hw_set_overclock(DdragonHW *hw, int oc) {
    if (oc < 1) oc = 1;
    if (oc > 4) oc = 4;
    hw->overclock = (uint8_t)oc;
}

void ddragon_hw_save_sub(const DdragonHW *hw, DdragonSubCpuSave *out) {
    memset(out, 0, sizeof(*out));
    out->a           = hw->sub_cpu.a;
    out->b           = hw->sub_cpu.b;
    out->cc          = hw->sub_cpu.cc;
    out->wai         = hw->sub_cpu.wai;
    out->x           = hw->sub_cpu.x;
    out->s           = hw->sub_cpu.s;
    out->pc          = hw->sub_cpu.pc;
    out->nmi_line    = hw->sub_cpu.nmi_line;
    out->nmi_pending = hw->sub_cpu.nmi_pending;
    out->irq_line    = hw->sub_cpu.irq_line;
    out->cli_delay   = hw->sub_cpu.cli_delay;
    out->stop        = hw->sub_cpu.stop;
    out->cycles      = hw->sub_cpu.cycles;
    memcpy(out->sub_ram, hw->sub_ram, sizeof(out->sub_ram));
}

void ddragon_hw_load_sub(DdragonHW *hw, const DdragonSubCpuSave *in) {
    memset(&hw->sub_cpu, 0, sizeof(hw->sub_cpu));
    hw->sub_cpu.a           = in->a;
    hw->sub_cpu.b           = in->b;
    hw->sub_cpu.cc          = in->cc;
    hw->sub_cpu.wai         = in->wai;
    hw->sub_cpu.x           = in->x;
    hw->sub_cpu.s           = in->s;
    hw->sub_cpu.pc          = in->pc;
    hw->sub_cpu.nmi_line    = in->nmi_line;
    hw->sub_cpu.nmi_pending = in->nmi_pending;
    hw->sub_cpu.irq_line    = in->irq_line;
    hw->sub_cpu.cli_delay   = in->cli_delay;
    hw->sub_cpu.stop        = in->stop;
    hw->sub_cpu.cycles      = in->cycles;
    memcpy(hw->sub_ram, in->sub_ram, sizeof(hw->sub_ram));
    sub_attach(hw);
}

void ddragon_hw_step_frame(DdragonHW *hw, M6809CPU *cpu, uint64_t target_cycles) {
    if (hw->state.cur_scanline == 0u && hw->state.cur_half == 0u) {
        hw->state.frame_base = cpu->cycles;
    }

    int oc = (hw->overclock >= 1u && hw->overclock <= 4u) ? (int)hw->overclock : 1;

    while (cpu->cycles < target_cycles && !cpu->missing_hit) {
        int line = (int)hw->state.cur_scanline;
        int half = (int)hw->state.cur_half;

        if (half == 0) {
            int vcount_old = scanline_to_vcount((line == 0) ? (DDRAGON_VTOTAL - 1) : (line - 1));
            int vcount     = scanline_to_vcount(line);

            /* MAME ddragon.cpp:110-116 */
            if (vcount == 0xF8) {
                m6809_set_nmi(cpu, 1);
                hw->state.nmi_count++;
            }
            if (!(vcount_old & 8) && (vcount & 8)) {
                m6809_set_firq(cpu, 1);
                hw->state.firq_count++;
            }
            hw->state.in_vblank = (line >= 240) ? 1u : 0u;
        }

        uint64_t nominal_end = hw->state.frame_base + (uint64_t)line * DDRAGON_CYCLES_PER_LINE
                             + (half ? DDRAGON_CYCLES_PER_LINE : (DDRAGON_CYCLES_PER_LINE >> 1));
        uint64_t slice_end = (nominal_end < target_cycles) ? nominal_end : target_cycles;

        if (slice_end > cpu->cycles) {
            if (oc <= 1) {
                game_m6809_run(cpu, slice_end);
            } else {
                uint64_t saved_base = cpu->cycles;
                uint64_t oc_target = saved_base + (slice_end - saved_base) * (uint64_t)oc;
                hw->in_oc_slice = 1u;
                hw->oc_slice_base = saved_base;
                game_m6809_run(cpu, oc_target);
                hw->in_oc_slice = 0u;
                uint64_t mapped = saved_base + (cpu->cycles - saved_base) / (uint64_t)oc;
                if (!cpu->missing_hit && mapped < slice_end) {
                    mapped = slice_end;
                }
                cpu->cycles = mapped;
            }
        }

        ddragon_hw_sync_sub(hw, ddragon_real_cycles(hw, cpu));

        if (!cpu->missing_hit && cpu->cycles >= nominal_end) {
            if (half == 0) {
                hw->state.cur_half = 1u;
            } else {
                if (line < 240 && hw->video) {
                    ddragon_video_render_scanline(hw->video, cpu->mem, hw, line);
                }
                hw->state.cur_half = 0u;
                hw->state.cur_scanline++;
                if (hw->state.cur_scanline >= (uint16_t)DDRAGON_VTOTAL) {
                    hw->state.cur_scanline = 0u;
                    hw->state.frame_base = cpu->cycles;
                    if (hw->video) {
                        hw->video->frame_rendered = 1;
                    }
                }
            }
        }
    }
}

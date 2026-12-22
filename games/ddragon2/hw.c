#include "hw.h"
#include "m6809_gen.h"
#include "z80_sub_gen.h"

#include <stdio.h>
#include <string.h>

static uint64_t ddragon2_real_cycles(const Ddragon2HW *hw, const M6809CPU *cpu) {
    if (hw->in_oc_slice && hw->overclock > 1u && cpu->cycles > hw->oc_slice_base) {
        return hw->oc_slice_base + (cpu->cycles - hw->oc_slice_base) / (uint64_t)hw->overclock;
    }
    return cpu->cycles;
}

static uint64_t main_to_sub_cyc(uint64_t main_cyc) {
    /* Sub Z80 @ 4.0 MHz, Main HD6309E @ 3.0 MHz => 4:3 */
    return (main_cyc * 4u) / 3u;
}

static int scanline_to_vcount(int scanline) {
    /* MAME ddragon.cpp:90-97 */
    int vcount = scanline + 8;
    if (vcount < 0x100) {
        return vcount;
    }
    return (vcount - 0x18) | 0x100;
}

static uint8_t sub_hw_read(Z80CPU *c, uint16_t addr) {
    (void)c;
    (void)addr;
    return 0xFFu;
}

static void sub_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    Ddragon2HW *hw = (Ddragon2HW *)c->user;
    (void)val;
    /* MAME ddragon.cpp:556-562 ddragon2_sub_map */
    if (addr == 0xD000u) {
        hw->state.sub_nmi_line = 0u;
        return;
    }
    if (addr == 0xE000u) {
        if (hw->main_cpu) {
            m6809_set_irq(hw->main_cpu, 1);
        }
        hw->state.main_irq_count++;
        return;
    }
}

static void sub_attach(Ddragon2HW *hw) {
    hw->sub_cpu.bank_start   = 0u;
    hw->sub_cpu.bank_end     = 0u;
    hw->sub_cpu.hw_read      = sub_hw_read;
    hw->sub_cpu.hw_write     = sub_hw_write;
    hw->sub_cpu.port_read    = NULL;
    hw->sub_cpu.port_write   = NULL;
    hw->sub_cpu.ram_exec     = NULL;
    hw->sub_cpu.user         = hw;
    hw->sub_cpu.missing_path = NULL;

    z80_set_pages(&hw->sub_cpu, 0x0000u, 0xBFFFu, Z80_PAGE_ROM);
    z80_set_pages(&hw->sub_cpu, 0xC000u, 0xC3FFu, Z80_PAGE_RAM);
    z80_set_pages(&hw->sub_cpu, 0xC400u, 0xFFFFu, Z80_PAGE_HW);
}

static void ddragon2_hw_sync_sub(Ddragon2HW *hw, uint64_t main_cyc) {
    uint64_t target_sub = main_to_sub_cyc(main_cyc);
    if (hw->state.sub_reset || hw->state.sub_halt) {
        hw->sub_cpu.cycles = target_sub;
        return;
    }
    if (!hw->sub_cpu.missing_hit && hw->sub_cpu.cycles < target_sub) {
        ddragon2_sub_z80_run(&hw->sub_cpu, target_sub);
        if (hw->sub_cpu.missing_hit) {
            hw->state.sub_miss_count++;
            fprintf(stderr, "[WARN] Double Dragon II sub Z80 missing PC=0x%04X from 0x%04X\n",
                    (unsigned)hw->sub_cpu.missing_pc, (unsigned)hw->sub_cpu.missing_from);
        }
    }
    if (hw->sub_cpu.cycles < target_sub) {
        hw->sub_cpu.cycles = target_sub;
    }
}

static void ddragon2_interrupt_ack(Ddragon2HW *hw, M6809CPU *c, uint8_t offset, uint8_t data) {
    uint64_t real_cyc = ddragon2_real_cycles(hw, c);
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
        case 3: /* 0x380E: Sound latch + NMI */
            hw->state.sound_cmd_count++;
            if (hw->audio) {
                ddragon2_audio_write_latch(hw->audio, data, real_cyc);
            }
            break;
        case 4: /* 0x380F: Sub Z80 NMI */
            ddragon2_hw_sync_sub(hw, real_cyc);
            if (!hw->state.sub_nmi_line) {
                hw->state.sub_nmi_line = 1u;
                hw->sub_cpu.nmi_pending = 1u;
                hw->state.sub_nmi_count++;
            }
            break;
        default:
            break;
    }
}

static uint8_t ddragon2_hw_read(M6809CPU *c, uint16_t addr) {
    Ddragon2HW *hw = (Ddragon2HW *)c->hw_ctx;
    if (addr >= 0x2000u && addr <= 0x27FFu) {
        /* comram mirrored 4x: readable only while sub CPU is reset or halted */
        if (!hw->state.sub_reset && !hw->state.sub_halt) {
            return 0xFFu;
        }
        return hw->sub_cpu.mem[0xC000u + (addr & 0x01FFu)];
    }
    switch (addr) {
        case 0x3800u: return hw->p1_in;
        case 0x3801u: return hw->p2_in;
        case 0x3802u: {
            uint64_t real_cyc = ddragon2_real_cycles(hw, c);
            ddragon2_hw_sync_sub(hw, real_cyc);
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
            ddragon2_interrupt_ack(hw, c, (uint8_t)(addr - 0x380Bu), 0xFFu);
            return 0xFFu;
        default:
            return 0xFFu;
    }
}

static void ddragon2_hw_write(M6809CPU *c, uint16_t addr, uint8_t val) {
    Ddragon2HW *hw = (Ddragon2HW *)c->hw_ctx;
    if (addr >= 0x3C00u && addr <= 0x3FFFu) {
        c->mem[addr] = val;
        if (hw->video) {
            uint16_t idx = (uint16_t)(addr & 0x01FFu);
            ddragon2_video_update_palette(hw->video, idx, c->mem[0x3C00u + idx], c->mem[0x3E00u + idx]);
        }
        return;
    }
    if (addr >= 0x2000u && addr <= 0x27FFu) {
        if (!hw->state.sub_reset && !hw->state.sub_halt) {
            return;
        }
        hw->sub_cpu.mem[0xC000u + (addr & 0x01FFu)] = val;
        return;
    }
    switch (addr) {
        case 0x3808u: {
            uint64_t real_cyc = ddragon2_real_cycles(hw, c);
            ddragon2_hw_sync_sub(hw, real_cyc);

            hw->state.scrollx_hi  = (uint8_t)(val & 0x01u);
            hw->state.scrolly_hi  = (uint8_t)((val >> 1) & 0x01u);
            hw->state.flip_screen = (uint8_t)((~val >> 2) & 0x01u);

            uint8_t new_reset = (val & 0x08u) ? 0u : 1u;
            uint8_t new_halt  = (val & 0x10u) ? 1u : 0u;
            if (hw->state.sub_reset && !new_reset) {
                uint64_t saved_sub_cyc = main_to_sub_cyc(real_cyc);
                z80_reset(&hw->sub_cpu);
                hw->sub_cpu.cycles = saved_sub_cyc;
                hw->state.sub_nmi_line = 0u;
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
            ddragon2_interrupt_ack(hw, c, (uint8_t)(addr - 0x380Bu), val);
            return;
        default:
            return;
    }
}

void ddragon2_hw_init(Ddragon2HW *hw, M6809CPU *main_cpu,
                      const uint8_t (*rom_banks)[0x4000],
                      const uint8_t *sub_rom,
                      Ddragon2Video *video, Ddragon2Audio *audio) {
    memset(hw, 0, sizeof(*hw));
    hw->main_cpu  = main_cpu;
    hw->rom_banks = rom_banks;
    hw->video     = video;
    hw->audio     = audio;
    hw->p1_in     = 0xFFu;
    hw->p2_in     = 0xFFu;
    hw->extra_in  = 0x07u;
    hw->dsw0      = 0xFFu;
    hw->dsw1      = 0x7Eu; /* 3 lives, Medium, Demo Sounds ON, Hurricane Normal, Timer Normal */
    hw->overclock = 1u;
    if (sub_rom) {
        memcpy(hw->sub_rom, sub_rom, sizeof(hw->sub_rom));
    }
    sub_attach(hw);
}

void ddragon2_hw_attach(Ddragon2HW *hw, M6809CPU *main_cpu) {
    hw->main_cpu           = main_cpu;
    main_cpu->bank_start   = 0x4000u;
    main_cpu->bank_end     = 0x8000u;
    main_cpu->hw_read      = ddragon2_hw_read;
    main_cpu->hw_write     = ddragon2_hw_write;
    main_cpu->ram_exec     = NULL;
    main_cpu->hw_ctx       = hw;

    /* MAME ddragon.cpp:500-520 ddragon2_main_map */
    m6809_map_pages(main_cpu, 0x00u, 0x1Fu, M6809_PAGE_RAM, M6809_PAGE_RAM);
    m6809_map_pages(main_cpu, 0x20u, 0x27u, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(main_cpu, 0x28u, 0x37u, M6809_PAGE_RAM, M6809_PAGE_RAM);
    m6809_map_pages(main_cpu, 0x38u, 0x3Bu, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(main_cpu, 0x3Cu, 0x3Fu, M6809_PAGE_RAM, M6809_PAGE_HW);
    m6809_map_pages(main_cpu, 0x40u, 0xFFu, M6809_PAGE_ROM, M6809_PAGE_ROM);

    sub_attach(hw);
}

void ddragon2_hw_reset(Ddragon2HW *hw, M6809CPU *main_cpu) {
    memset(&hw->state, 0, sizeof(hw->state));
    hw->in_oc_slice   = 0u;
    hw->oc_slice_base = 0u;

    hw->state.sub_reset = 1u;
    hw->state.sub_halt  = 0u;

    memset(&hw->sub_cpu, 0, sizeof(hw->sub_cpu));
    memcpy(&hw->sub_cpu.mem[0x0000], hw->sub_rom, sizeof(hw->sub_rom));
    sub_attach(hw);
    z80_reset(&hw->sub_cpu);

    ddragon2_hw_attach(hw, main_cpu);
}

void ddragon2_hw_sync_banks_after_load(Ddragon2HW *hw, M6809CPU *cpu) {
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

void ddragon2_hw_set_overclock(Ddragon2HW *hw, int oc) {
    if (oc < 1) oc = 1;
    if (oc > 4) oc = 4;
    hw->overclock = (uint8_t)oc;
}

void ddragon2_hw_save_sub(const Ddragon2HW *hw, Ddragon2SubCpuSave *out) {
    memset(out, 0, sizeof(*out));
    out->af          = hw->sub_cpu.af;
    out->bc          = hw->sub_cpu.bc;
    out->de          = hw->sub_cpu.de;
    out->hl          = hw->sub_cpu.hl;
    out->af2         = hw->sub_cpu.af2;
    out->bc2         = hw->sub_cpu.bc2;
    out->de2         = hw->sub_cpu.de2;
    out->hl2         = hw->sub_cpu.hl2;
    out->ix          = hw->sub_cpu.ix;
    out->iy          = hw->sub_cpu.iy;
    out->sp          = hw->sub_cpu.sp;
    out->pc          = hw->sub_cpu.pc;
    out->i           = hw->sub_cpu.i;
    out->r           = hw->sub_cpu.r;
    out->iff1        = hw->sub_cpu.iff1;
    out->iff2        = hw->sub_cpu.iff2;
    out->im          = hw->sub_cpu.im;
    out->halted      = hw->sub_cpu.halted;
    out->nmi_pending = hw->sub_cpu.nmi_pending;
    out->irq_pending = hw->sub_cpu.irq_pending;
    out->irq_vec     = hw->sub_cpu.irq_vec;
    out->ei_delay    = hw->sub_cpu.ei_delay;
    out->cycles      = hw->sub_cpu.cycles;
    memcpy(out->ram, &hw->sub_cpu.mem[0xC000], sizeof(out->ram));
}

void ddragon2_hw_load_sub(Ddragon2HW *hw, const Ddragon2SubCpuSave *in) {
    memset(&hw->sub_cpu, 0, sizeof(hw->sub_cpu));
    memcpy(&hw->sub_cpu.mem[0x0000], hw->sub_rom, sizeof(hw->sub_rom));
    memcpy(&hw->sub_cpu.mem[0xC000], in->ram, sizeof(in->ram));
    hw->sub_cpu.af          = in->af;
    hw->sub_cpu.bc          = in->bc;
    hw->sub_cpu.de          = in->de;
    hw->sub_cpu.hl          = in->hl;
    hw->sub_cpu.af2         = in->af2;
    hw->sub_cpu.bc2         = in->bc2;
    hw->sub_cpu.de2         = in->de2;
    hw->sub_cpu.hl2         = in->hl2;
    hw->sub_cpu.ix          = in->ix;
    hw->sub_cpu.iy          = in->iy;
    hw->sub_cpu.sp          = in->sp;
    hw->sub_cpu.pc          = in->pc;
    hw->sub_cpu.i           = in->i;
    hw->sub_cpu.r           = in->r;
    hw->sub_cpu.iff1        = in->iff1;
    hw->sub_cpu.iff2        = in->iff2;
    hw->sub_cpu.im          = in->im;
    hw->sub_cpu.halted      = in->halted;
    hw->sub_cpu.nmi_pending = in->nmi_pending;
    hw->sub_cpu.irq_pending = in->irq_pending;
    hw->sub_cpu.irq_vec     = in->irq_vec;
    hw->sub_cpu.ei_delay    = in->ei_delay;
    hw->sub_cpu.cycles      = in->cycles;
    sub_attach(hw);
}

void ddragon2_hw_step_frame(Ddragon2HW *hw, M6809CPU *cpu, uint64_t target_cycles) {
    if (hw->state.cur_scanline == 0u && hw->state.cur_half == 0u) {
        hw->state.frame_base = cpu->cycles;
    }

    int oc = (hw->overclock >= 1u && hw->overclock <= 4u) ? (int)hw->overclock : 1;

    while (cpu->cycles < target_cycles && !cpu->missing_hit) {
        int line = (int)hw->state.cur_scanline;
        int half = (int)hw->state.cur_half;

        if (half == 0) {
            int vcount_old = scanline_to_vcount((line == 0) ? (DDRAGON2_VTOTAL - 1) : (line - 1));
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

        uint64_t nominal_end = hw->state.frame_base + (uint64_t)line * DDRAGON2_CYCLES_PER_LINE
                             + (half ? DDRAGON2_CYCLES_PER_LINE : (DDRAGON2_CYCLES_PER_LINE >> 1));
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

        ddragon2_hw_sync_sub(hw, ddragon2_real_cycles(hw, cpu));

        if (!cpu->missing_hit && cpu->cycles >= nominal_end) {
            if (half == 0) {
                hw->state.cur_half = 1u;
            } else {
                if (line < 240 && hw->video) {
                    ddragon2_video_render_scanline(hw->video, cpu->mem, hw, line);
                }
                hw->state.cur_half = 0u;
                hw->state.cur_scanline++;
                if (hw->state.cur_scanline >= (uint16_t)DDRAGON2_VTOTAL) {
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

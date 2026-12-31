#include "hw.h"

#include <string.h>

void popeye_decrypt_rom(const uint8_t *raw, uint8_t *out, uint32_t len) {
    /* Exact tpp2_state::decrypt_rom (MAME popeye.cpp:74-84):
     *   addr = bitswap<16>(i, 15,14,13,12,11,10,8,7,6,3,9,5,4,2,1,0) ^ 0x3F
     *   out[i] = bitswap<8>(raw[addr], 3,4,2,5,1,6,0,7)
     */
    for (uint32_t i = 0; i < len; i++) {
        uint32_t src_addr = (
            (i & 0xFC00u)
            | (((i >> 8) & 1u) << 9)
            | (((i >> 7) & 1u) << 8)
            | (((i >> 6) & 1u) << 7)
            | (((i >> 3) & 1u) << 6)
            | (((i >> 9) & 1u) << 5)
            | (((i >> 5) & 1u) << 4)
            | (((i >> 4) & 1u) << 3)
            | (i & 0x0007u)
        ) ^ 0x3Fu;
        uint8_t v = raw[src_addr];
        out[i] = (uint8_t)(
            (((v >> 3) & 1u) << 7)
            | (((v >> 4) & 1u) << 6)
            | (((v >> 2) & 1u) << 5)
            | (((v >> 5) & 1u) << 4)
            | (((v >> 1) & 1u) << 3)
            | (((v >> 6) & 1u) << 2)
            | ((v & 1u) << 1)
            | ((v >> 7) & 1u)
        );
    }
}

void popeye_hw_init(PopeyeHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->dsw0 = 0x5Fu; /* Coinage 1C/1C, unused bit 4=1, copyright Nintendo */
    hw->dsw1 = 0x3Du; /* 3 lives, Easy, 40000 bonus, demo sounds On, Upright */
}

static uint8_t popeye_ay_port_a_r(void *user) {
    const PopeyeHW *hw = (const PopeyeHW *)user;
    uint8_t bit = (uint8_t)((hw->dsw1 >> (hw->dswbit & 7u)) & 1u);
    return (uint8_t)((hw->dsw0 & 0x7Fu) | (bit << 7));
}

static void popeye_ay_port_b_w(void *user, uint8_t val) {
    PopeyeHW *hw = (PopeyeHW *)user;
    hw->flip_screen = (uint8_t)(val & 1u);
    hw->dswbit = (uint8_t)((val >> 1) & 7u);
}

void popeye_hw_attach_ay_ports(PopeyeHW *hw) {
    if (hw->audio) {
        popeye_audio_attach_ports(hw->audio, popeye_ay_port_a_r, popeye_ay_port_b_w, hw);
    }
}

static uint8_t popeye_hw_read(Z80CPU *c, uint16_t addr) {
    PopeyeHW *hw = (PopeyeHW *)c->user;
    if (addr == 0xE000u) {
        if (hw->prot_shift == 0u) {
            return hw->prot1;
        }
        return (uint8_t)(((hw->prot1 << hw->prot_shift) |
                          (hw->prot0 >> (8u - hw->prot_shift))) & 0xFFu);
    }
    if (addr == 0xE001u) {
        return 0x00u;
    }
    return 0xFFu;
}

static void popeye_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    PopeyeHW *hw = (PopeyeHW *)c->user;
    if (addr >= 0xC000u && addr < 0xE000u) {
        uint16_t off = (uint16_t)(addr & 0x0FFFu);
        int shift = (addr & 0x1000u) ? 4 : 0;
        hw->background_ram[off] = (uint8_t)((hw->background_ram[off] & (uint8_t)~(0x0Fu << shift)) |
                                            ((val & 0x0Fu) << shift));
        return;
    }
    if (addr == 0xE000u) {
        hw->prot_shift = (uint8_t)(val & 0x07u);
        return;
    }
    if (addr == 0xE001u) {
        hw->prot0 = hw->prot1;
        hw->prot1 = val;
        return;
    }
}

static uint8_t popeye_port_read(Z80CPU *c, uint16_t port) {
    PopeyeHW *hw = (PopeyeHW *)c->user;
    switch (port & 0xFFu) {
        case 0x00u:
            return hw->p1;
        case 0x01u:
            return hw->p2;
        case 0x02u:
            return (uint8_t)((hw->sys & (uint8_t)~0x10u) | ((hw->field ^ 1u) << 4));
        case 0x03u:
            if (hw->audio) {
                return popeye_audio_read_ay(hw->audio, c->cycles);
            }
            return 0xFFu;
        default:
            return 0xFFu;
    }
}

static void popeye_port_write(Z80CPU *c, uint16_t port, uint8_t val) {
    PopeyeHW *hw = (PopeyeHW *)c->user;
    switch (port & 0xFFu) {
        case 0x00u:
            if (hw->audio) {
                popeye_audio_write_addr(hw->audio, c->cycles, val);
            }
            break;
        case 0x01u:
            if (hw->audio) {
                popeye_audio_write_data(hw->audio, c->cycles, val);
            }
            break;
        default:
            break;
    }
}

static int popeye_ram_exec(Z80CPU *c, uint16_t pc) {
    PopeyeHW *hw = (PopeyeHW *)c->user;

    /* Routine 1 (copied from 0x4B03): 0x8E7A = CB <op>; RET
     * Patched at 0x8E7B with 0x46 | (bit << 3) for BIT b,(HL); RET (initially 0x00 = RLC B).
     */
    if (pc == 0x8E7Au) {
        uint8_t pfx = c->mem[0x8E7Au];
        uint8_t op  = c->mem[0x8E7Bu];
        uint8_t ret = c->mem[0x8E7Cu];
        if (pfx == 0xCBu && ret == 0xC9u) {
            if ((op & 0xC7u) == 0x46u) {
                int bit = (int)((op >> 3) & 7u);
                uint8_t v = rt_r8(c, REG_HL);
                z80_bit_mem(c, bit, v, REG_H);
            } else if (op == 0x00u) {
                REG_B = z80_rlc(c, REG_B);
            } else {
                return 0;
            }
            c->pc = rt_pop16(c);
            c->cycles += 22u;
            z80_inc_r(c, 3u);
            hw->ram_exec_hits++;
            return 1;
        }
        return 0;
    }

    /* Routine 2 (copied from 0x4B03): 0x8E7E = <1-byte op>; RET
     * Patched at 0x8E7E with 0x00 (NOP), 0xEB (EX DE,HL), 0x2C (INC L), or 0x2D (DEC L).
     */
    if (pc == 0x8E7Eu) {
        uint8_t op  = c->mem[0x8E7Eu];
        uint8_t ret = c->mem[0x8E7Fu];
        if (ret == 0xC9u) {
            switch (op) {
                case 0x00u: break;
                case 0xEBu: z80_ex_de_hl(c); break;
                case 0x2Cu: REG_L = z80_inc8(c, REG_L); break;
                case 0x2Du: REG_L = z80_dec8(c, REG_L); break;
                default: return 0;
            }
            c->pc = rt_pop16(c);
            c->cycles += 14u;
            z80_inc_r(c, 2u);
            hw->ram_exec_hits++;
            return 1;
        }
        return 0;
    }

    /* Routine 3 (copied from 0x4BFD): checksum anti-tamper stub
     *   8EA0: CALL 0x4BF5
     *   8EA3: DEC A; RET Z; LD HL,0x8FDD; DEC (HL); RET
     */
    if (pc == 0x8EA0u && c->mem[0x8EA0u] == 0xCDu &&
        c->mem[0x8EA1u] == 0xF5u && c->mem[0x8EA2u] == 0x4Bu) {
        rt_push16(c, 0x8EA3u);
        c->pc = 0x4BF5u;
        c->cycles += 17u;
        z80_inc_r(c, 1u);
        hw->ram_exec_hits++;
        return 1;
    }

    if (pc == 0x8EA3u && c->mem[0x8EA3u] == 0x3Du && c->mem[0x8EA4u] == 0xC8u) {
        REG_A = z80_dec8(c, REG_A);
        if (REG_F & FLAG_Z) {
            c->pc = rt_pop16(c);
            c->cycles += 15u;
            z80_inc_r(c, 2u);
        } else {
            REG_HL = 0x8FDDu;
            rt_w8(c, 0x8FDDu, z80_dec8(c, rt_r8(c, 0x8FDDu)));
            c->pc = rt_pop16(c);
            c->cycles += 40u;
            z80_inc_r(c, 5u);
        }
        hw->ram_exec_hits++;
        return 1;
    }

    return 0;
}

void popeye_hw_attach(Z80CPU *cpu, PopeyeHW *hw) {
    /* Memory map (tpp2_state::maincpu_program_map, popeye.cpp:176-200) */
    z80_set_pages(cpu, 0x0000u, 0x7FFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0x8000u, 0x87FFu, Z80_PAGE_HW);  /* unpopulated */
    z80_set_pages(cpu, 0x8800u, 0x8FFFu, Z80_PAGE_RAM); /* low RAM + DMA source + high RAM */
    z80_set_pages(cpu, 0x9000u, 0x9FFFu, Z80_PAGE_HW);  /* unmapped */
    z80_set_pages(cpu, 0xA000u, 0xA7FFu, Z80_PAGE_RAM); /* videoram + colorram */
    z80_set_pages(cpu, 0xA800u, 0xFFFFu, Z80_PAGE_HW);  /* background_ram + protection + unmapped */

    cpu->hw_read    = popeye_hw_read;
    cpu->hw_write   = popeye_hw_write;
    cpu->port_read  = popeye_port_read;
    cpu->port_write = popeye_port_write;
    cpu->ram_exec   = popeye_ram_exec;
    cpu->user       = hw;
    cpu->bank_start = 0u;
    cpu->bank_end   = 0u;

    popeye_hw_attach_ay_ports(hw);
}

#include "cpurt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const uint8_t z80_parity[256] = {
    4,0,0,4,0,4,4,0,0,4,4,0,4,0,0,4, 0,4,4,0,4,0,0,4,4,0,0,4,0,4,4,0,
    0,4,4,0,4,0,0,4,4,0,0,4,0,4,4,0, 4,0,0,4,0,4,4,0,0,4,4,0,4,0,0,4,
    0,4,4,0,4,0,0,4,4,0,0,4,0,4,4,0, 4,0,0,4,0,4,4,0,0,4,4,0,4,0,0,4,
    4,0,0,4,0,4,4,0,0,4,4,0,4,0,0,4, 0,4,4,0,4,0,0,4,4,0,0,4,0,4,4,0,
    0,4,4,0,4,0,0,4,4,0,0,4,0,4,4,0, 4,0,0,4,0,4,4,0,0,4,4,0,4,0,0,4,
    4,0,0,4,0,4,4,0,0,4,4,0,4,0,0,4, 0,4,4,0,4,0,0,4,4,0,0,4,0,4,4,0,
    4,0,0,4,0,4,4,0,0,4,4,0,4,0,0,4, 0,4,4,0,4,0,0,4,4,0,0,4,0,4,4,0,
    0,4,4,0,4,0,0,4,4,0,0,4,0,4,4,0, 4,0,0,4,0,4,4,0,0,4,4,0,4,0,0,4,
};

static inline uint8_t szxy(uint8_t v) {
    return (uint8_t)((v & (FLAG_S | FLAG_Y | FLAG_X)) | (v == 0 ? FLAG_Z : 0));
}

static inline uint8_t szxyp(uint8_t v) {
    return (uint8_t)(szxy(v) | z80_parity[v]);
}

void z80_reset(Z80CPU *c) {
    c->af.w = 0x0040u; /* F = FLAG_Z matching MAME z80_device::device_start */
    c->bc.w = 0;
    c->de.w = 0;
    c->hl.w = 0;
    c->af2.w = 0;
    c->bc2.w = 0;
    c->de2.w = 0;
    c->hl2.w = 0;
    c->ix.w = 0xFFFFu; /* IX/IY reset to FFFF in MAME */
    c->iy.w = 0xFFFFu;
    c->sp = 0;
    c->pc = 0;
    c->i = 0;
    c->r = 0;
    c->iff1 = 0;
    c->iff2 = 0;
    c->im = 0;
    c->halted = 0;
    c->nmi_pending = 0;
    c->irq_pending = 0;
    c->irq_vec = 0x0038u;
    c->ei_delay = 0;
    c->stop = 0;
    c->rom_bank = 0u;
    c->missing_hit = 0;
    c->missing_pc = 0;
    c->missing_from = 0;
    c->missing_key = 0u;
    c->missing_from_key = 0u;
    c->last_key = 0u;
    if (!c->missing_path) {
        c->missing_path = "faltantes.txt";
    }
    c->cycles = 0;
}

void z80_set_pages(Z80CPU *c, uint16_t start, uint16_t end_inclusive, uint8_t flag) {
    unsigned p0 = (unsigned)(start >> 8);
    unsigned p1 = (unsigned)(end_inclusive >> 8);
    for (unsigned p = p0; p <= p1 && p < 256u; p++) {
        c->page_flags[p] = flag;
    }
}

static int file_contains_key(const char *path, uint32_t key) {
    FILE *fp = fopen(path, "r");
    if (!fp) {
        return 0;
    }
    char line[256];
    while (fgets(line, sizeof(line), fp)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '\0' || *p == '\n' || *p == '\r' || *p == '#' || *p == ';') {
            continue;
        }
        unsigned long parsed = strtoul(p, NULL, 16);
        if ((uint32_t)(parsed & 0xFFFFFFul) == key) {
            fclose(fp);
            return 1;
        }
    }
    fclose(fp);
    return 0;
}

void rt_missing_key(Z80CPU *c, uint32_t key, uint32_t from_key) {
    const char *path = c->missing_path ? c->missing_path : "faltantes.txt";

    if (!file_contains_key(path, key)) {
        FILE *fp = fopen(path, "a");
        if (fp) {
            if (key > 0xFFFFu) {
                fprintf(fp, "0x%06X  # jump from 0x%06X\n", (unsigned)key, (unsigned)from_key);
            } else if (from_key > 0xFFFFu) {
                fprintf(fp, "0x%04X  # jump from 0x%06X\n", (unsigned)key, (unsigned)from_key);
            } else {
                fprintf(fp, "0x%04X  # jump from 0x%04X\n", (unsigned)key, (unsigned)from_key);
            }
            fclose(fp);
        } else {
            fprintf(stderr, "[ERROR] Could not open '%s' to log 0x%06X\n", path, (unsigned)key);
        }
    }

    c->missing_hit = 1;
    c->missing_key = key;
    c->missing_from_key = from_key;
    c->missing_pc = (uint16_t)(key & 0xFFFFu);
    c->missing_from = (uint16_t)(from_key & 0xFFFFu);
    c->stop = 1;

    if (key > 0xFFFFu || from_key > 0xFFFFu) {
        fprintf(stderr,
                "[MISSING] KEY=0x%06X (from 0x%06X) is not recompiled; logged to '%s'\n",
                (unsigned)key, (unsigned)from_key, path);
    } else {
        fprintf(stderr,
                "[MISSING] PC=0x%04X (from 0x%04X) is not recompiled; logged to '%s'\n",
                (unsigned)key, (unsigned)from_key, path);
    }
}

void rt_missing(Z80CPU *c, uint16_t pc, uint16_t from_pc) {
    rt_missing_key(c, (uint32_t)pc, (uint32_t)from_pc);
}

/* 8-bit ALU */
void z80_add8(Z80CPU *c, uint8_t v) {
    uint8_t a = REG_A;
    uint16_t res = (uint16_t)a + (uint16_t)v;
    uint8_t r8 = (uint8_t)res;
    uint8_t f = szxy(r8);
    if ((a & 0x0Fu) + (v & 0x0Fu) > 0x0Fu) f |= FLAG_H;
    if (!((a ^ v) & 0x80u) && ((a ^ r8) & 0x80u)) f |= FLAG_PV;
    if (res & 0x100u) f |= FLAG_C;
    REG_A = r8;
    REG_F = f;
}

void z80_adc8(Z80CPU *c, uint8_t v) {
    uint8_t a = REG_A;
    uint8_t cin = (REG_F & FLAG_C) ? 1u : 0u;
    uint16_t res = (uint16_t)a + (uint16_t)v + (uint16_t)cin;
    uint8_t r8 = (uint8_t)res;
    uint8_t f = szxy(r8);
    if ((a & 0x0Fu) + (v & 0x0Fu) + cin > 0x0Fu) f |= FLAG_H;
    if (!((a ^ v) & 0x80u) && ((a ^ r8) & 0x80u)) f |= FLAG_PV;
    if (res & 0x100u) f |= FLAG_C;
    REG_A = r8;
    REG_F = f;
}

void z80_sub8(Z80CPU *c, uint8_t v) {
    uint8_t a = REG_A;
    uint16_t res = (uint16_t)a - (uint16_t)v;
    uint8_t r8 = (uint8_t)res;
    uint8_t f = (uint8_t)(szxy(r8) | FLAG_N);
    if ((a & 0x0Fu) < (v & 0x0Fu)) f |= FLAG_H;
    if (((a ^ v) & (a ^ r8)) & 0x80u) f |= FLAG_PV;
    if (res & 0x100u) f |= FLAG_C;
    REG_A = r8;
    REG_F = f;
}

void z80_sbc8(Z80CPU *c, uint8_t v) {
    uint8_t a = REG_A;
    uint8_t cin = (REG_F & FLAG_C) ? 1u : 0u;
    uint16_t res = (uint16_t)a - (uint16_t)v - (uint16_t)cin;
    uint8_t r8 = (uint8_t)res;
    uint8_t f = (uint8_t)(szxy(r8) | FLAG_N);
    if ((int)(a & 0x0Fu) - (int)(v & 0x0Fu) - (int)cin < 0) f |= FLAG_H;
    if (((a ^ v) & (a ^ r8)) & 0x80u) f |= FLAG_PV;
    if (res & 0x100u) f |= FLAG_C;
    REG_A = r8;
    REG_F = f;
}

void z80_and8(Z80CPU *c, uint8_t v) {
    uint8_t r8 = (uint8_t)(REG_A & v);
    REG_A = r8;
    REG_F = (uint8_t)(szxyp(r8) | FLAG_H);
}

void z80_or8(Z80CPU *c, uint8_t v) {
    uint8_t r8 = (uint8_t)(REG_A | v);
    REG_A = r8;
    REG_F = szxyp(r8);
}

void z80_xor8(Z80CPU *c, uint8_t v) {
    uint8_t r8 = (uint8_t)(REG_A ^ v);
    REG_A = r8;
    REG_F = szxyp(r8);
}

void z80_cp8(Z80CPU *c, uint8_t v) {
    uint8_t a = REG_A;
    uint16_t res = (uint16_t)a - (uint16_t)v;
    uint8_t r8 = (uint8_t)res;
    /* In CP, undocumented X/Y flags come from operand `v`, not result */
    uint8_t f = (uint8_t)((r8 & FLAG_S) | (r8 == 0 ? FLAG_Z : 0) | (v & (FLAG_Y | FLAG_X)) | FLAG_N);
    if ((a & 0x0Fu) < (v & 0x0Fu)) f |= FLAG_H;
    if (((a ^ v) & (a ^ r8)) & 0x80u) f |= FLAG_PV;
    if (res & 0x100u) f |= FLAG_C;
    REG_F = f;
}

uint8_t z80_inc8(Z80CPU *c, uint8_t v) {
    uint8_t r8 = (uint8_t)(v + 1u);
    uint8_t f = (uint8_t)((REG_F & FLAG_C) | szxy(r8));
    if ((v & 0x0Fu) == 0x0Fu) f |= FLAG_H;
    if (v == 0x7Fu) f |= FLAG_PV;
    REG_F = f;
    return r8;
}

uint8_t z80_dec8(Z80CPU *c, uint8_t v) {
    uint8_t r8 = (uint8_t)(v - 1u);
    uint8_t f = (uint8_t)((REG_F & FLAG_C) | szxy(r8) | FLAG_N);
    if ((v & 0x0Fu) == 0x00u) f |= FLAG_H;
    if (v == 0x80u) f |= FLAG_PV;
    REG_F = f;
    return r8;
}

void z80_daa(Z80CPU *c) {
    uint8_t orig = REG_A;
    uint8_t a = orig;
    uint8_t n = (REG_F & FLAG_N) ? 1u : 0u;
    uint8_t h = (REG_F & FLAG_H) ? 1u : 0u;
    uint8_t cf = (REG_F & FLAG_C) ? 1u : 0u;

    if (n) {
        if (h || ((orig & 0x0Fu) > 9u)) a = (uint8_t)(a - 6u);
        if (cf || (orig > 0x99u)) a = (uint8_t)(a - 0x60u);
    } else {
        if (h || ((orig & 0x0Fu) > 9u)) a = (uint8_t)(a + 6u);
        if (cf || (orig > 0x99u)) a = (uint8_t)(a + 0x60u);
    }

    uint8_t f = szxyp(a);
    if (n) f |= FLAG_N;
    if ((orig ^ a) & FLAG_H) f |= FLAG_H;
    if (cf || (orig > 0x99u)) f |= FLAG_C;
    REG_A = a;
    REG_F = f;
}

void z80_cpl(Z80CPU *c) {
    REG_A = (uint8_t)(~REG_A);
    REG_F = (uint8_t)((REG_F & (FLAG_S | FLAG_Z | FLAG_PV | FLAG_C)) |
                      (REG_A & (FLAG_Y | FLAG_X)) | FLAG_H | FLAG_N);
}

void z80_neg(Z80CPU *c) {
    uint8_t v = REG_A;
    REG_A = 0;
    z80_sub8(c, v);
}

void z80_scf(Z80CPU *c) {
    REG_F = (uint8_t)((REG_F & (FLAG_S | FLAG_Z | FLAG_PV)) |
                      (REG_A & (FLAG_Y | FLAG_X)) | FLAG_C);
}

void z80_ccf(Z80CPU *c) {
    uint8_t old_c = REG_F & FLAG_C;
    uint8_t f = (uint8_t)((REG_F & (FLAG_S | FLAG_Z | FLAG_PV)) |
                          (REG_A & (FLAG_Y | FLAG_X)));
    if (old_c) f |= FLAG_H;
    else f |= FLAG_C;
    REG_F = f;
}

/* 16-bit ALU */
uint16_t z80_add16(Z80CPU *c, uint16_t a, uint16_t b) {
    uint32_t res = (uint32_t)a + (uint32_t)b;
    uint16_t r16 = (uint16_t)res;
    uint8_t f = (uint8_t)((REG_F & (FLAG_S | FLAG_Z | FLAG_PV)) |
                          ((uint8_t)(r16 >> 8) & (FLAG_Y | FLAG_X)));
    if (((a & 0x0FFFu) + (b & 0x0FFFu)) > 0x0FFFu) f |= FLAG_H;
    if (res & 0x10000u) f |= FLAG_C;
    REG_F = f;
    return r16;
}

void z80_adc16(Z80CPU *c, uint16_t v) {
    uint16_t hl = REG_HL;
    uint32_t cin = (REG_F & FLAG_C) ? 1u : 0u;
    uint32_t res = (uint32_t)hl + (uint32_t)v + cin;
    uint16_t r16 = (uint16_t)res;
    uint8_t f = (uint8_t)(((uint8_t)(r16 >> 8) & (FLAG_S | FLAG_Y | FLAG_X)) |
                          (r16 == 0 ? FLAG_Z : 0));
    if (((hl & 0x0FFFu) + (v & 0x0FFFu) + cin) > 0x0FFFu) f |= FLAG_H;
    if (!((hl ^ v) & 0x8000u) && ((hl ^ r16) & 0x8000u)) f |= FLAG_PV;
    if (res & 0x10000u) f |= FLAG_C;
    REG_HL = r16;
    REG_F = f;
}

void z80_sbc16(Z80CPU *c, uint16_t v) {
    uint16_t hl = REG_HL;
    uint32_t cin = (REG_F & FLAG_C) ? 1u : 0u;
    uint32_t res = (uint32_t)hl - (uint32_t)v - cin;
    uint16_t r16 = (uint16_t)res;
    uint8_t f = (uint8_t)(((uint8_t)(r16 >> 8) & (FLAG_S | FLAG_Y | FLAG_X)) |
                          (r16 == 0 ? FLAG_Z : 0) | FLAG_N);
    if ((int32_t)(hl & 0x0FFFu) - (int32_t)(v & 0x0FFFu) - (int32_t)cin < 0) f |= FLAG_H;
    if (((hl ^ v) & (hl ^ r16)) & 0x8000u) f |= FLAG_PV;
    if (res & 0x10000u) f |= FLAG_C;
    REG_HL = r16;
    REG_F = f;
}

/* Accumulator rotates (do NOT alter S, Z, PV) */
void z80_rlca(Z80CPU *c) {
    uint8_t a = REG_A;
    uint8_t cf = (a & 0x80u) ? 1u : 0u;
    a = (uint8_t)((a << 1) | cf);
    REG_A = a;
    REG_F = (uint8_t)((REG_F & (FLAG_S | FLAG_Z | FLAG_PV)) | (a & (FLAG_Y | FLAG_X)) | cf);
}

void z80_rrca(Z80CPU *c) {
    uint8_t a = REG_A;
    uint8_t cf = a & 1u;
    a = (uint8_t)((a >> 1) | (cf << 7));
    REG_A = a;
    REG_F = (uint8_t)((REG_F & (FLAG_S | FLAG_Z | FLAG_PV)) | (a & (FLAG_Y | FLAG_X)) | cf);
}

void z80_rla(Z80CPU *c) {
    uint8_t a = REG_A;
    uint8_t old_c = REG_F & FLAG_C;
    uint8_t cf = (a & 0x80u) ? 1u : 0u;
    a = (uint8_t)((a << 1) | old_c);
    REG_A = a;
    REG_F = (uint8_t)((REG_F & (FLAG_S | FLAG_Z | FLAG_PV)) | (a & (FLAG_Y | FLAG_X)) | cf);
}

void z80_rra(Z80CPU *c) {
    uint8_t a = REG_A;
    uint8_t old_c = (REG_F & FLAG_C) ? 0x80u : 0u;
    uint8_t cf = a & 1u;
    a = (uint8_t)((a >> 1) | old_c);
    REG_A = a;
    REG_F = (uint8_t)((REG_F & (FLAG_S | FLAG_Z | FLAG_PV)) | (a & (FLAG_Y | FLAG_X)) | cf);
}

/* CB rotates / shifts */
uint8_t z80_rlc(Z80CPU *c, uint8_t v) {
    uint8_t cf = (v & 0x80u) ? 1u : 0u;
    uint8_t r8 = (uint8_t)((v << 1) | cf);
    REG_F = (uint8_t)(szxyp(r8) | cf);
    return r8;
}

uint8_t z80_rrc(Z80CPU *c, uint8_t v) {
    uint8_t cf = v & 1u;
    uint8_t r8 = (uint8_t)((v >> 1) | (cf << 7));
    REG_F = (uint8_t)(szxyp(r8) | cf);
    return r8;
}

uint8_t z80_rl(Z80CPU *c, uint8_t v) {
    uint8_t old_c = REG_F & FLAG_C;
    uint8_t cf = (v & 0x80u) ? 1u : 0u;
    uint8_t r8 = (uint8_t)((v << 1) | old_c);
    REG_F = (uint8_t)(szxyp(r8) | cf);
    return r8;
}

uint8_t z80_rr(Z80CPU *c, uint8_t v) {
    uint8_t old_c = (REG_F & FLAG_C) ? 0x80u : 0u;
    uint8_t cf = v & 1u;
    uint8_t r8 = (uint8_t)((v >> 1) | old_c);
    REG_F = (uint8_t)(szxyp(r8) | cf);
    return r8;
}

uint8_t z80_sla(Z80CPU *c, uint8_t v) {
    uint8_t cf = (v & 0x80u) ? 1u : 0u;
    uint8_t r8 = (uint8_t)(v << 1);
    REG_F = (uint8_t)(szxyp(r8) | cf);
    return r8;
}

uint8_t z80_sra(Z80CPU *c, uint8_t v) {
    uint8_t cf = v & 1u;
    uint8_t r8 = (uint8_t)((v >> 1) | (v & 0x80u));
    REG_F = (uint8_t)(szxyp(r8) | cf);
    return r8;
}

uint8_t z80_sll(Z80CPU *c, uint8_t v) {
    uint8_t cf = (v & 0x80u) ? 1u : 0u;
    uint8_t r8 = (uint8_t)((v << 1) | 1u);
    REG_F = (uint8_t)(szxyp(r8) | cf);
    return r8;
}

uint8_t z80_srl(Z80CPU *c, uint8_t v) {
    uint8_t cf = v & 1u;
    uint8_t r8 = (uint8_t)(v >> 1);
    REG_F = (uint8_t)(szxyp(r8) | cf);
    return r8;
}

void z80_bit(Z80CPU *c, int b, uint8_t v) {
    uint8_t masked = (uint8_t)(v & (1u << b));
    uint8_t f = (uint8_t)((REG_F & FLAG_C) | FLAG_H | (v & (FLAG_Y | FLAG_X)));
    if (masked == 0) f |= (uint8_t)(FLAG_Z | FLAG_PV);
    if (masked & 0x80u) f |= FLAG_S;
    REG_F = f;
}

void z80_bit_mem(Z80CPU *c, int b, uint8_t v, uint8_t addr_hi) {
    uint8_t masked = (uint8_t)(v & (1u << b));
    uint8_t f = (uint8_t)((REG_F & FLAG_C) | FLAG_H | (addr_hi & (FLAG_Y | FLAG_X)));
    if (masked == 0) f |= (uint8_t)(FLAG_Z | FLAG_PV);
    if (masked & 0x80u) f |= FLAG_S;
    REG_F = f;
}

/* ED specials */
void z80_rld(Z80CPU *c) {
    uint8_t a = REG_A;
    uint8_t m = rt_r8(c, REG_HL);
    uint8_t new_m = (uint8_t)((m << 4) | (a & 0x0Fu));
    a = (uint8_t)((a & 0xF0u) | (m >> 4));
    rt_w8(c, REG_HL, new_m);
    REG_A = a;
    REG_F = (uint8_t)((REG_F & FLAG_C) | szxyp(a));
}

void z80_rrd(Z80CPU *c) {
    uint8_t a = REG_A;
    uint8_t m = rt_r8(c, REG_HL);
    uint8_t new_m = (uint8_t)((m >> 4) | ((a & 0x0Fu) << 4));
    a = (uint8_t)((a & 0xF0u) | (m & 0x0Fu));
    rt_w8(c, REG_HL, new_m);
    REG_A = a;
    REG_F = (uint8_t)((REG_F & FLAG_C) | szxyp(a));
}

void z80_ld_a_ir(Z80CPU *c, uint8_t v) {
    REG_A = v;
    uint8_t f = (uint8_t)((REG_F & FLAG_C) | szxy(v));
    if (c->iff2) f |= FLAG_PV;
    REG_F = f;
}

/* Exchanges */
void z80_ex_af(Z80CPU *c) {
    uint16_t t = c->af.w;
    c->af.w = c->af2.w;
    c->af2.w = t;
}

void z80_exx(Z80CPU *c) {
    uint16_t t;
    t = c->bc.w; c->bc.w = c->bc2.w; c->bc2.w = t;
    t = c->de.w; c->de.w = c->de2.w; c->de2.w = t;
    t = c->hl.w; c->hl.w = c->hl2.w; c->hl2.w = t;
}

void z80_ex_de_hl(Z80CPU *c) {
    uint16_t t = c->de.w;
    c->de.w = c->hl.w;
    c->hl.w = t;
}

void z80_ex_sp(Z80CPU *c, uint16_t *reg) {
    uint16_t tmp = rt_r16(c, c->sp);
    rt_w16(c, c->sp, *reg);
    *reg = tmp;
}

/* Block instructions (single iteration) */
void z80_ldi(Z80CPU *c) {
    uint8_t v = rt_r8(c, REG_HL);
    rt_w8(c, REG_DE, v);
    REG_HL = (uint16_t)(REG_HL + 1u);
    REG_DE = (uint16_t)(REG_DE + 1u);
    REG_BC = (uint16_t)(REG_BC - 1u);
    uint8_t n = (uint8_t)(v + REG_A);
    uint8_t f = (uint8_t)(REG_F & (FLAG_S | FLAG_Z | FLAG_C));
    if (n & 0x02u) f |= FLAG_Y;
    if (n & 0x08u) f |= FLAG_X;
    if (REG_BC != 0) f |= FLAG_PV;
    REG_F = f;
}

void z80_ldd(Z80CPU *c) {
    uint8_t v = rt_r8(c, REG_HL);
    rt_w8(c, REG_DE, v);
    REG_HL = (uint16_t)(REG_HL - 1u);
    REG_DE = (uint16_t)(REG_DE - 1u);
    REG_BC = (uint16_t)(REG_BC - 1u);
    uint8_t n = (uint8_t)(v + REG_A);
    uint8_t f = (uint8_t)(REG_F & (FLAG_S | FLAG_Z | FLAG_C));
    if (n & 0x02u) f |= FLAG_Y;
    if (n & 0x08u) f |= FLAG_X;
    if (REG_BC != 0) f |= FLAG_PV;
    REG_F = f;
}

static void z80_cpx_common(Z80CPU *c, int16_t step) {
    uint8_t a = REG_A;
    uint8_t v = rt_r8(c, REG_HL);
    uint8_t r = (uint8_t)(a - v);
    uint8_t h = ((a & 0x0Fu) < (v & 0x0Fu)) ? 1u : 0u;
    REG_HL = (uint16_t)(REG_HL + (uint16_t)step);
    REG_BC = (uint16_t)(REG_BC - 1u);
    uint8_t n = (uint8_t)(r - h);
    uint8_t f = (uint8_t)((REG_F & FLAG_C) | FLAG_N | (r & FLAG_S) | (r == 0 ? FLAG_Z : 0));
    if (h) f |= FLAG_H;
    if (n & 0x02u) f |= FLAG_Y;
    if (n & 0x08u) f |= FLAG_X;
    if (REG_BC != 0) f |= FLAG_PV;
    REG_F = f;
}

void z80_cpi(Z80CPU *c) { z80_cpx_common(c, 1); }
void z80_cpd(Z80CPU *c) { z80_cpx_common(c, -1); }

static void z80_inx_common(Z80CPU *c, int16_t step) {
    uint8_t v = rt_port_r(c, REG_BC);
    rt_w8(c, REG_HL, v);
    REG_HL = (uint16_t)(REG_HL + (uint16_t)step);
    uint8_t b = (uint8_t)(REG_B - 1u);
    REG_B = b;
    uint8_t k = (uint8_t)(v + (uint8_t)(REG_C + step));
    uint8_t f = (uint8_t)(szxy(b) | ((v & 0x80u) ? FLAG_N : 0));
    if ((int)(v + (uint8_t)(REG_C + step)) > 255) f |= (uint8_t)(FLAG_H | FLAG_C);
    f |= z80_parity[(k & 7u) ^ b];
    REG_F = f;
}

void z80_ini(Z80CPU *c) { z80_inx_common(c, 1); }
void z80_ind(Z80CPU *c) { z80_inx_common(c, -1); }

static void z80_outx_common(Z80CPU *c, int16_t step) {
    uint8_t v = rt_r8(c, REG_HL);
    uint8_t b = (uint8_t)(REG_B - 1u);
    REG_B = b;
    rt_port_w(c, REG_BC, v);
    REG_HL = (uint16_t)(REG_HL + (uint16_t)step);
    uint8_t k = (uint8_t)(v + REG_L);
    uint8_t f = (uint8_t)(szxy(b) | ((v & 0x80u) ? FLAG_N : 0));
    if ((uint16_t)v + (uint16_t)REG_L > 255u) f |= (uint8_t)(FLAG_H | FLAG_C);
    f |= z80_parity[(k & 7u) ^ b];
    REG_F = f;
}

void z80_outi(Z80CPU *c) { z80_outx_common(c, 1); }
void z80_outd(Z80CPU *c) { z80_outx_common(c, -1); }

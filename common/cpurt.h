#ifndef ARCADE_CPURT_H
#define ARCADE_CPURT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Z80 status flag bits (S Z Y H X P/V N C) */
#define FLAG_S  0x80u
#define FLAG_Z  0x40u
#define FLAG_Y  0x20u
#define FLAG_H  0x10u
#define FLAG_X  0x08u
#define FLAG_PV 0x04u
#define FLAG_N  0x02u
#define FLAG_C  0x01u

/* 256-byte page access flags for fast generic memory-map dispatch */
#define Z80_PAGE_HW         0u /* Route reads and writes to hw_read / hw_write */
#define Z80_PAGE_ROM        1u /* Read directly from mem[]; ignore writes */
#define Z80_PAGE_RAM        2u /* Read and write directly to mem[] */
#define Z80_PAGE_RAM_NOTIFY 3u /* Read/write mem[], and notify hw_write on write */

/* Little-endian overlapping register pair */
typedef union {
    uint16_t w;
    struct {
        uint8_t l;
        uint8_t h;
    } b;
} Z80Pair;

typedef struct Z80CPU Z80CPU;

typedef uint8_t (*Z80ReadCb)(Z80CPU *c, uint16_t addr);
typedef void    (*Z80WriteCb)(Z80CPU *c, uint16_t addr, uint8_t val);
typedef int     (*Z80RamExecCb)(Z80CPU *c, uint16_t pc);

struct Z80CPU {
    Z80Pair af, bc, de, hl;
    Z80Pair af2, bc2, de2, hl2;
    Z80Pair ix, iy;
    uint16_t sp;
    uint16_t pc;
    uint8_t  i;
    uint8_t  r;
    uint8_t  iff1;
    uint8_t  iff2;
    uint8_t  im;
    uint8_t  halted;
    uint8_t  nmi_pending;
    uint8_t  irq_pending;
    uint16_t irq_vec;
    uint8_t  ei_delay;
    uint8_t  stop;

    /* Optional ROM banking (bank_start == bank_end == 0 when flat/unbanked) */
    uint8_t  rom_bank;
    uint16_t bank_start;
    uint16_t bank_end;

    /* Missing jump-target tracking */
    uint8_t  missing_hit;
    uint16_t missing_pc;
    uint16_t missing_from;
    uint32_t missing_key;
    uint32_t missing_from_key;
    uint32_t last_key;
    const char *missing_path;

    uint64_t cycles;

    /* Full 64 KB address space backing ROM and mapped RAM */
    uint8_t mem[0x10000];

    /* Per-256-byte-page memory map flags (configured by each game driver) */
    uint8_t page_flags[256];

    /* Hardware callbacks for MMIO and Z80 I/O ports */
    Z80ReadCb  hw_read;
    Z80WriteCb hw_write;
    Z80ReadCb    port_read;
    Z80WriteCb   port_write;
    Z80RamExecCb ram_exec;
    void *user;
};

/* Convenience register macros */
#define REG_A   (c->af.b.h)
#define REG_F   (c->af.b.l)
#define REG_B   (c->bc.b.h)
#define REG_C   (c->bc.b.l)
#define REG_D   (c->de.b.h)
#define REG_E   (c->de.b.l)
#define REG_H   (c->hl.b.h)
#define REG_L   (c->hl.b.l)
#define REG_IXH (c->ix.b.h)
#define REG_IXL (c->ix.b.l)
#define REG_IYH (c->iy.b.h)
#define REG_IYL (c->iy.b.l)
#define REG_AF  (c->af.w)
#define REG_BC  (c->bc.w)
#define REG_DE  (c->de.w)
#define REG_HL  (c->hl.w)
#define REG_IX  (c->ix.w)
#define REG_IY  (c->iy.w)
#define REG_SP  (c->sp)

/* Bank-aware 24-bit dispatch key */
#define Z80_DISPATCH_KEY(c) \
    (((c)->pc >= (c)->bank_start && (c)->pc < (c)->bank_end) \
        ? (((uint32_t)(c)->rom_bank << 16) | (uint32_t)(c)->pc) \
        : (uint32_t)(c)->pc)

/* Lifecycle, page mapping & missing target logger */
void z80_reset(Z80CPU *c);
void z80_set_pages(Z80CPU *c, uint16_t start, uint16_t end_inclusive, uint8_t flag);
void rt_missing_key(Z80CPU *c, uint32_t key, uint32_t from_key);
void rt_missing(Z80CPU *c, uint16_t pc, uint16_t from_pc);

static inline void z80_inc_r(Z80CPU *c, uint8_t n) {
    c->r = (uint8_t)((c->r & 0x80u) | ((c->r + n) & 0x7Fu));
}

/* Generic O(1) page-flagged memory helpers */
static inline uint8_t rt_r8(Z80CPU *c, uint16_t addr) {
    uint8_t fl = c->page_flags[addr >> 8];
    if (fl != Z80_PAGE_HW) {
        return c->mem[addr];
    }
    if (c->hw_read) {
        return c->hw_read(c, addr);
    }
    return 0xFFu;
}

static inline void rt_w8(Z80CPU *c, uint16_t addr, uint8_t val) {
    uint8_t fl = c->page_flags[addr >> 8];
    if (fl == Z80_PAGE_ROM) {
        return;
    }
    if (fl == Z80_PAGE_RAM) {
        c->mem[addr] = val;
        return;
    }
    if (fl == Z80_PAGE_RAM_NOTIFY) {
        c->mem[addr] = val;
        if (c->hw_write) {
            c->hw_write(c, addr, val);
        }
        return;
    }
    if (c->hw_write) {
        c->hw_write(c, addr, val);
    }
}

static inline uint16_t rt_r16(Z80CPU *c, uint16_t addr) {
    uint8_t lo = rt_r8(c, addr);
    uint8_t hi = rt_r8(c, (uint16_t)(addr + 1u));
    return (uint16_t)((uint16_t)lo | ((uint16_t)hi << 8));
}

static inline void rt_w16(Z80CPU *c, uint16_t addr, uint16_t val) {
    rt_w8(c, addr, (uint8_t)(val & 0xFFu));
    rt_w8(c, (uint16_t)(addr + 1u), (uint8_t)((val >> 8) & 0xFFu));
}

static inline void rt_push16(Z80CPU *c, uint16_t val) {
    c->sp = (uint16_t)(c->sp - 2u);
    rt_w16(c, c->sp, val);
}

static inline uint16_t rt_pop16(Z80CPU *c) {
    uint16_t v = rt_r16(c, c->sp);
    c->sp = (uint16_t)(c->sp + 2u);
    return v;
}

static inline uint8_t rt_port_r(Z80CPU *c, uint16_t port) {
    if (c->port_read) {
        return c->port_read(c, port);
    }
    return 0xFFu;
}

static inline void rt_port_w(Z80CPU *c, uint16_t port, uint8_t val) {
    if (c->port_write) {
        c->port_write(c, port, val);
    }
}

/* Parity table (FLAG_PV set when even parity) */
extern const uint8_t z80_parity[256];

/* 8-bit ALU & flags (matching MAME src/devices/cpu/z80/z80.cpp) */
void z80_add8(Z80CPU *c, uint8_t v);
void z80_adc8(Z80CPU *c, uint8_t v);
void z80_sub8(Z80CPU *c, uint8_t v);
void z80_sbc8(Z80CPU *c, uint8_t v);
void z80_and8(Z80CPU *c, uint8_t v);
void z80_or8 (Z80CPU *c, uint8_t v);
void z80_xor8(Z80CPU *c, uint8_t v);
void z80_cp8 (Z80CPU *c, uint8_t v);
uint8_t z80_inc8(Z80CPU *c, uint8_t v);
uint8_t z80_dec8(Z80CPU *c, uint8_t v);
void z80_daa(Z80CPU *c);
void z80_cpl(Z80CPU *c);
void z80_neg(Z80CPU *c);
void z80_scf(Z80CPU *c);
void z80_ccf(Z80CPU *c);

/* 16-bit ALU */
uint16_t z80_add16(Z80CPU *c, uint16_t a, uint16_t b);
void z80_adc16(Z80CPU *c, uint16_t v);
void z80_sbc16(Z80CPU *c, uint16_t v);

/* Accumulator rotates (preserve S, Z, PV) */
void z80_rlca(Z80CPU *c);
void z80_rrca(Z80CPU *c);
void z80_rla(Z80CPU *c);
void z80_rra(Z80CPU *c);

/* CB rotates / shifts */
uint8_t z80_rlc(Z80CPU *c, uint8_t v);
uint8_t z80_rrc(Z80CPU *c, uint8_t v);
uint8_t z80_rl (Z80CPU *c, uint8_t v);
uint8_t z80_rr (Z80CPU *c, uint8_t v);
uint8_t z80_sla(Z80CPU *c, uint8_t v);
uint8_t z80_sra(Z80CPU *c, uint8_t v);
uint8_t z80_sll(Z80CPU *c, uint8_t v);
uint8_t z80_srl(Z80CPU *c, uint8_t v);

void z80_bit(Z80CPU *c, int b, uint8_t v);
void z80_bit_mem(Z80CPU *c, int b, uint8_t v, uint8_t addr_hi);

/* ED specials */
void z80_rld(Z80CPU *c);
void z80_rrd(Z80CPU *c);
void z80_ld_a_ir(Z80CPU *c, uint8_t v);

/* Exchange helpers */
void z80_ex_af(Z80CPU *c);
void z80_exx(Z80CPU *c);
void z80_ex_de_hl(Z80CPU *c);
void z80_ex_sp(Z80CPU *c, uint16_t *reg);

/* Single-step block instructions */
void z80_ldi(Z80CPU *c);
void z80_ldd(Z80CPU *c);
void z80_cpi(Z80CPU *c);
void z80_cpd(Z80CPU *c);
void z80_ini(Z80CPU *c);
void z80_ind(Z80CPU *c);
void z80_outi(Z80CPU *c);
void z80_outd(Z80CPU *c);

/* Condition test helper */
static inline int z80_cc_nz(const Z80CPU *c) { return (c->af.b.l & FLAG_Z) == 0; }
static inline int z80_cc_z (const Z80CPU *c) { return (c->af.b.l & FLAG_Z) != 0; }
static inline int z80_cc_nc(const Z80CPU *c) { return (c->af.b.l & FLAG_C) == 0; }
static inline int z80_cc_c (const Z80CPU *c) { return (c->af.b.l & FLAG_C) != 0; }
static inline int z80_cc_po(const Z80CPU *c) { return (c->af.b.l & FLAG_PV) == 0; }
static inline int z80_cc_pe(const Z80CPU *c) { return (c->af.b.l & FLAG_PV) != 0; }
static inline int z80_cc_p (const Z80CPU *c) { return (c->af.b.l & FLAG_S) == 0; }
static inline int z80_cc_m (const Z80CPU *c) { return (c->af.b.l & FLAG_S) != 0; }

#ifdef __cplusplus
}
#endif

#endif /* ARCADE_CPURT_H */

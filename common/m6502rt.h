#ifndef ARCADE_M6502RT_H
#define ARCADE_M6502RT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* MOS 6502 / Ricoh RP2A03 status register bits (N V - B D I Z C) */
#define M6502_P_C 0x01u
#define M6502_P_Z 0x02u
#define M6502_P_I 0x04u
#define M6502_P_D 0x08u
#define M6502_P_B 0x10u
#define M6502_P_U 0x20u
#define M6502_P_V 0x40u
#define M6502_P_N 0x80u

/* MOS 6502 hardware vectors */
#define M6502_VEC_NMI   0xFFFAu
#define M6502_VEC_RESET 0xFFFCu
#define M6502_VEC_IRQ   0xFFFEu

/* 256-byte page access flags for fast memory-map dispatch */
#define M6502_PAGE_ROM        0u
#define M6502_PAGE_RAM        1u
#define M6502_PAGE_RAM_NOTIFY 2u
#define M6502_PAGE_HW         3u

typedef struct M6502CPU M6502CPU;

typedef uint8_t (*M6502ReadCb)(M6502CPU *c, uint16_t addr);
typedef void    (*M6502WriteCb)(M6502CPU *c, uint16_t addr, uint8_t val);

struct M6502CPU {
    /* Architectural registers */
    uint8_t  a, x, y, sp, p;
    uint16_t pc;

    /* Variant & interrupt state */
    uint8_t  decimal_disabled; /* 1 for Ricoh RP2A03 (NES / VS. System) */
    uint8_t  nmi_line;
    uint8_t  nmi_pending;
    uint8_t  irq_line;

    /* Execution timing */
    uint64_t cycles;

    /* 64 KB address space & per-256-byte-page dispatch flags */
    uint8_t  mem[0x10000];
    uint8_t  page_r_flags[256];
    uint8_t  page_w_flags[256];

    /* Hardware MMIO callbacks */
    M6502ReadCb  hw_read;
    M6502WriteCb hw_write;
    void        *hw_ctx;

    /* Runtime stop & missing jump-target tracking */
    int         stop;
    int         missing_hit;
    uint16_t    missing_pc;
    uint16_t    missing_from;
    uint16_t    last_pc;
    const char *missing_path;
};

/* Lifecycle, mapping, interrupts & diagnostics */
void m6502_reset(M6502CPU *c);
void m6502_map_pages(M6502CPU *c, uint8_t first_page, uint8_t last_page,
                     uint8_t r_flag, uint8_t w_flag);
void m6502_set_nmi(M6502CPU *c, int asserted);
void m6502_set_irq(M6502CPU *c, int asserted);
void m6502_take_nmi(M6502CPU *c);
void m6502_take_irq(M6502CPU *c);
void m6502_take_brk(M6502CPU *c, uint16_t next_pc);
void m6502_log_missing(M6502CPU *c, uint16_t pc, uint16_t from_pc);

/* Memory helpers (little-endian 16-bit) */
static inline uint8_t m6502_r8(M6502CPU *c, uint16_t addr) {
    uint8_t fl = c->page_r_flags[addr >> 8];
    if (fl != M6502_PAGE_HW) {
        return c->mem[addr];
    }
    return c->hw_read ? c->hw_read(c, addr) : 0xFFu;
}

static inline void m6502_w8(M6502CPU *c, uint16_t addr, uint8_t val) {
    uint8_t fl = c->page_w_flags[addr >> 8];
    if (fl == M6502_PAGE_RAM) {
        c->mem[addr] = val;
    } else if (fl == M6502_PAGE_RAM_NOTIFY) {
        c->mem[addr] = val;
        if (c->hw_write) {
            c->hw_write(c, addr, val);
        }
    } else if (fl == M6502_PAGE_HW) {
        if (c->hw_write) {
            c->hw_write(c, addr, val);
        }
    }
}

static inline uint16_t m6502_r16(M6502CPU *c, uint16_t addr) {
    uint8_t lo = m6502_r8(c, addr);
    uint8_t hi = m6502_r8(c, (uint16_t)(addr + 1u));
    return (uint16_t)((uint16_t)lo | ((uint16_t)hi << 8));
}

/* NMOS 6502 page-boundary wrap bug for JMP ($xxFF) */
static inline uint16_t m6502_r16_bug(M6502CPU *c, uint16_t addr) {
    uint16_t hi_addr = (uint16_t)((addr & 0xFF00u) | ((addr + 1u) & 0x00FFu));
    uint8_t lo = m6502_r8(c, addr);
    uint8_t hi = m6502_r8(c, hi_addr);
    return (uint16_t)((uint16_t)lo | ((uint16_t)hi << 8));
}

/* Zero-page wrapped 16-bit read for (zp,X) and (zp),Y */
static inline uint16_t m6502_r16_zp(M6502CPU *c, uint8_t zp) {
    uint8_t lo = m6502_r8(c, zp);
    uint8_t hi = m6502_r8(c, (uint8_t)(zp + 1u));
    return (uint16_t)((uint16_t)lo | ((uint16_t)hi << 8));
}

static inline void m6502_push(M6502CPU *c, uint8_t val) {
    m6502_w8(c, (uint16_t)(0x0100u | c->sp), val);
    c->sp--;
}

static inline uint8_t m6502_pop(M6502CPU *c) {
    c->sp++;
    return m6502_r8(c, (uint16_t)(0x0100u | c->sp));
}

static inline uint8_t m6502_set_nz(M6502CPU *c, uint8_t val) {
    c->p = (uint8_t)((c->p & ~(M6502_P_N | M6502_P_Z))
                     | (val & M6502_P_N)
                     | ((val == 0u) ? M6502_P_Z : 0u));
    return val;
}

static inline void m6502_adc(M6502CPU *c, uint8_t val) {
    uint8_t a = c->a;
    uint16_t carry = (c->p & M6502_P_C) ? 1u : 0u;
    uint16_t sum = (uint16_t)a + (uint16_t)val + carry;
    uint8_t res = (uint8_t)sum;
    uint8_t p = (uint8_t)(c->p & ~(M6502_P_C | M6502_P_Z | M6502_P_V | M6502_P_N));

    if (!c->decimal_disabled && (c->p & M6502_P_D)) {
        /* NMOS 6502 BCD ADC */
        int al = (int)(a & 0x0Fu) + (int)(val & 0x0Fu) + (int)carry;
        if (al > 9) al += 6;
        int total = (int)(a & 0xF0u) + (int)(val & 0xF0u) + ((al > 0x0F) ? 0x10 : 0) + (al & 0x0F);
        if ((~(a ^ val) & (a ^ (uint8_t)sum)) & 0x80u) p |= M6502_P_V;
        if (total > 0x9F) total += 0x60;
        if (total > 0xFF) p |= M6502_P_C;
        if (res == 0u)    p |= M6502_P_Z;
        if ((uint8_t)total & 0x80u) p |= M6502_P_N;
        c->a = (uint8_t)total;
        c->p = p;
        return;
    }

    if (sum > 0xFFu) p |= M6502_P_C;
    if (res == 0u)   p |= M6502_P_Z;
    if (res & 0x80u) p |= M6502_P_N;
    if ((~(a ^ val) & (a ^ res)) & 0x80u) p |= M6502_P_V;
    c->a = res;
    c->p = p;
}

static inline void m6502_sbc(M6502CPU *c, uint8_t val) {
    if (c->decimal_disabled || !(c->p & M6502_P_D)) {
        m6502_adc(c, (uint8_t)(val ^ 0xFFu));
        return;
    }
    /* NMOS 6502 BCD SBC */
    uint8_t a = c->a;
    int carry = (c->p & M6502_P_C) ? 1 : 0;
    int diff_bin = (int)a - (int)val - (1 - carry);
    uint8_t res_bin = (uint8_t)diff_bin;
    int al = (int)(a & 0x0Fu) - (int)(val & 0x0Fu) - (1 - carry);
    if (al < 0) al -= 6;
    int ah = (int)(a >> 4) - (int)(val >> 4) - ((al < 0) ? 1 : 0);
    if (ah < 0) ah -= 6;
    uint8_t p = (uint8_t)(c->p & ~(M6502_P_C | M6502_P_Z | M6502_P_V | M6502_P_N));
    if (diff_bin >= 0) p |= M6502_P_C;
    if (res_bin == 0u) p |= M6502_P_Z;
    if (res_bin & 0x80u) p |= M6502_P_N;
    if (((a ^ res_bin) & (a ^ val)) & 0x80u) p |= M6502_P_V;
    c->a = (uint8_t)(((ah & 0x0F) << 4) | (al & 0x0F));
    c->p = p;
}

static inline void m6502_cmp(M6502CPU *c, uint8_t reg, uint8_t val) {
    uint16_t diff = (uint16_t)reg - (uint16_t)val;
    uint8_t r = (uint8_t)diff;
    c->p = (uint8_t)((c->p & ~(M6502_P_C | M6502_P_Z | M6502_P_N))
                     | ((reg >= val) ? M6502_P_C : 0u)
                     | ((r == 0u) ? M6502_P_Z : 0u)
                     | (r & M6502_P_N));
}

static inline void m6502_bit(M6502CPU *c, uint8_t val) {
    uint8_t p = (uint8_t)(c->p & ~(M6502_P_N | M6502_P_V | M6502_P_Z));
    p |= (uint8_t)(val & (M6502_P_N | M6502_P_V));
    if ((c->a & val) == 0u) p |= M6502_P_Z;
    c->p = p;
}

static inline uint8_t m6502_asl(M6502CPU *c, uint8_t val) {
    if (val & 0x80u) c->p |= M6502_P_C;
    else             c->p &= (uint8_t)~M6502_P_C;
    return m6502_set_nz(c, (uint8_t)(val << 1));
}

static inline uint8_t m6502_lsr(M6502CPU *c, uint8_t val) {
    if (val & 0x01u) c->p |= M6502_P_C;
    else             c->p &= (uint8_t)~M6502_P_C;
    return m6502_set_nz(c, (uint8_t)(val >> 1));
}

static inline uint8_t m6502_rol(M6502CPU *c, uint8_t val) {
    uint8_t cin = (c->p & M6502_P_C) ? 1u : 0u;
    if (val & 0x80u) c->p |= M6502_P_C;
    else             c->p &= (uint8_t)~M6502_P_C;
    return m6502_set_nz(c, (uint8_t)((val << 1) | cin));
}

static inline uint8_t m6502_ror(M6502CPU *c, uint8_t val) {
    uint8_t cin = (c->p & M6502_P_C) ? 0x80u : 0u;
    if (val & 0x01u) c->p |= M6502_P_C;
    else             c->p &= (uint8_t)~M6502_P_C;
    return m6502_set_nz(c, (uint8_t)((val >> 1) | cin));
}

#ifdef __cplusplus
}
#endif

#endif /* ARCADE_M6502RT_H */

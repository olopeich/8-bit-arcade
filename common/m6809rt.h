#ifndef ARCADE_M6809RT_H
#define ARCADE_M6809RT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* MC6809 Condition Code bits (E F H I N Z V C) */
#define M6809_CC_C 0x01u
#define M6809_CC_V 0x02u
#define M6809_CC_Z 0x04u
#define M6809_CC_N 0x08u
#define M6809_CC_I 0x10u
#define M6809_CC_H 0x20u
#define M6809_CC_F 0x40u
#define M6809_CC_E 0x80u

/* MC6809 hardware & software interrupt vectors */
#define M6809_VEC_SWI3  0xFFF2u
#define M6809_VEC_SWI2  0xFFF4u
#define M6809_VEC_FIRQ  0xFFF6u
#define M6809_VEC_IRQ   0xFFF8u
#define M6809_VEC_SWI   0xFFFAu
#define M6809_VEC_NMI   0xFFFCu
#define M6809_VEC_RESET 0xFFFEu

/* 256-byte page access flags for fast memory-map dispatch */
#define M6809_PAGE_ROM        0u
#define M6809_PAGE_RAM        1u
#define M6809_PAGE_RAM_NOTIFY 2u
#define M6809_PAGE_HW         3u

/* Big-endian register pair on little-endian host: D = (A << 8) | B */
typedef union {
    struct {
        uint8_t b;
        uint8_t a;
    };
    uint16_t d;
} M6809Pair;

typedef struct M6809CPU M6809CPU;

typedef uint8_t  (*M6809ReadCb)(M6809CPU *c, uint16_t addr);
typedef void     (*M6809WriteCb)(M6809CPU *c, uint16_t addr, uint8_t val);
typedef int      (*M6809RamExecCb)(M6809CPU *c, uint32_t key);
typedef uint32_t (*M6809KeyCb)(const M6809CPU *c, uint16_t pc);

struct M6809CPU {
    /* Architectural registers */
    M6809Pair d;
    uint16_t  x, y, u, s, pc;
    uint8_t   dp, cc;

    /* Interrupt & wait state */
    uint8_t   irq_line;
    uint8_t   irq_hold;
    uint8_t   firq_line;
    uint8_t   firq_hold;
    uint8_t   nmi_line;
    uint8_t   nmi_asserted;
    uint8_t   lds_encountered;
    uint8_t   sync_wait;
    uint8_t   cwai_wait;

    /* ROM banking (bank_start == bank_end == 0 when unbanked) */
    uint8_t   rom_bank;
    uint16_t  bank_start;
    uint16_t  bank_end;

    /* Execution timing */
    uint64_t  cycles;

    /* 64 KB address space & per-256-byte-page dispatch flags */
    uint8_t   mem[0x10000];
    uint8_t   page_r_flags[256];
    uint8_t   page_w_flags[256];

    /* Hardware MMIO callbacks */
    M6809ReadCb    hw_read;
    M6809WriteCb   hw_write;
    M6809RamExecCb ram_exec;
    M6809KeyCb     dispatch_key_cb;
    void         (*set_lines)(M6809CPU *c, uint8_t val);
    void          *hw_ctx;

    /* Runtime stop & missing jump-target tracking */
    int         stop;
    int         missing_hit;
    uint32_t    missing_key;
    uint32_t    missing_from;
    uint32_t    last_key;
    const char *missing_path;
};

/* Bank-aware 24-bit dispatch key */
#define M6809_DISPATCH_KEY(c) \
    ((c)->dispatch_key_cb \
        ? (c)->dispatch_key_cb((c), (c)->pc) \
        : (((c)->pc >= (c)->bank_start && (c)->pc < (c)->bank_end) \
            ? (((uint32_t)(c)->rom_bank << 16) | (uint32_t)(c)->pc) \
            : (uint32_t)(c)->pc))

/* Lifecycle, mapping, interrupts & diagnostics */
void m6809_reset(M6809CPU *c);
void m6809_map_pages(M6809CPU *c, uint8_t first_page, uint8_t last_page,
                     uint8_t r_flag, uint8_t w_flag);
void m6809_set_irq(M6809CPU *c, int asserted);
void m6809_hold_irq(M6809CPU *c);
void m6809_set_firq(M6809CPU *c, int asserted);
void m6809_hold_firq(M6809CPU *c);
void m6809_set_nmi(M6809CPU *c, int asserted);
void m6809_log_missing(M6809CPU *c, uint32_t key, uint32_t from_key);

/* Memory helpers (big-endian 16-bit) */
static inline uint8_t m6809_r8(M6809CPU *c, uint16_t addr) {
    uint8_t fl = c->page_r_flags[addr >> 8];
    if (fl != M6809_PAGE_HW) {
        return c->mem[addr];
    }
    return c->hw_read ? c->hw_read(c, addr) : 0xFFu;
}

static inline void m6809_w8(M6809CPU *c, uint16_t addr, uint8_t val) {
    uint8_t fl = c->page_w_flags[addr >> 8];
    if (fl == M6809_PAGE_RAM) {
        c->mem[addr] = val;
    } else if (fl == M6809_PAGE_RAM_NOTIFY) {
        c->mem[addr] = val;
        if (c->hw_write) {
            c->hw_write(c, addr, val);
        }
    } else if (fl == M6809_PAGE_HW) {
        if (c->hw_write) {
            c->hw_write(c, addr, val);
        }
    }
}

static inline uint16_t m6809_r16(M6809CPU *c, uint16_t addr) {
    uint8_t hi = m6809_r8(c, addr);
    uint8_t lo = m6809_r8(c, (uint16_t)(addr + 1u));
    return (uint16_t)(((uint16_t)hi << 8) | lo);
}

static inline void m6809_w16(M6809CPU *c, uint16_t addr, uint16_t val) {
    m6809_w8(c, addr, (uint8_t)(val >> 8));
    m6809_w8(c, (uint16_t)(addr + 1u), (uint8_t)(val & 0xFFu));
}

/* Exact MAME m6809inl.h:209-237 flag calculation helpers */
static inline uint8_t m6809_set_flags8(M6809CPU *c, uint8_t mask,
                                       uint8_t a, uint8_t b, uint32_t r) {
    uint8_t cc = (uint8_t)(c->cc & ~mask);
    if ((mask & M6809_CC_H) && ((a ^ b ^ r) & 0x10u))             cc |= M6809_CC_H;
    if ((mask & M6809_CC_N) && (r & 0x80u))                       cc |= M6809_CC_N;
    if ((mask & M6809_CC_Z) && ((uint8_t)r == 0u))                cc |= M6809_CC_Z;
    if ((mask & M6809_CC_V) && ((a ^ b ^ r ^ (r >> 1)) & 0x80u))  cc |= M6809_CC_V;
    if ((mask & M6809_CC_C) && (r & 0x100u))                      cc |= M6809_CC_C;
    c->cc = cc;
    return (uint8_t)r;
}

static inline uint16_t m6809_set_flags16(M6809CPU *c, uint8_t mask,
                                         uint16_t a, uint16_t b, uint32_t r) {
    uint8_t cc = (uint8_t)(c->cc & ~mask);
    if ((mask & M6809_CC_N) && (r & 0x8000u))                       cc |= M6809_CC_N;
    if ((mask & M6809_CC_Z) && ((uint16_t)r == 0u))                 cc |= M6809_CC_Z;
    if ((mask & M6809_CC_V) && ((a ^ b ^ r ^ (r >> 1)) & 0x8000u))  cc |= M6809_CC_V;
    if ((mask & M6809_CC_C) && (r & 0x10000u))                      cc |= M6809_CC_C;
    c->cc = cc;
    return (uint16_t)r;
}

/* 8-bit & 16-bit ALU operations */
static inline uint8_t m6809_add8(M6809CPU *c, uint8_t a, uint8_t b) {
    uint32_t r = (uint32_t)a + (uint32_t)b;
    return m6809_set_flags8(c, M6809_CC_H | M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, a, b, r);
}

static inline uint8_t m6809_adc8(M6809CPU *c, uint8_t a, uint8_t b) {
    uint32_t r = (uint32_t)a + (uint32_t)b + ((c->cc & M6809_CC_C) ? 1u : 0u);
    return m6809_set_flags8(c, M6809_CC_H | M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, a, b, r);
}

static inline uint8_t m6809_sub8(M6809CPU *c, uint8_t a, uint8_t b) {
    uint32_t r = (uint32_t)a - (uint32_t)b;
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, a, b, r);
}

static inline uint8_t m6809_sbc8(M6809CPU *c, uint8_t a, uint8_t b) {
    uint32_t r = (uint32_t)a - (uint32_t)b - ((c->cc & M6809_CC_C) ? 1u : 0u);
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, a, b, r);
}

static inline void m6809_cmp8(M6809CPU *c, uint8_t a, uint8_t b) {
    (void)m6809_sub8(c, a, b);
}

static inline uint16_t m6809_add16(M6809CPU *c, uint16_t a, uint16_t b) {
    uint32_t r = (uint32_t)a + (uint32_t)b;
    return m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, a, b, r);
}

static inline uint16_t m6809_sub16(M6809CPU *c, uint16_t a, uint16_t b) {
    uint32_t r = (uint32_t)a - (uint32_t)b;
    return m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, a, b, r);
}

static inline void m6809_cmp16(M6809CPU *c, uint16_t a, uint16_t b) {
    (void)m6809_sub16(c, a, b);
}

static inline uint8_t m6809_and8(M6809CPU *c, uint8_t a, uint8_t b) {
    c->cc &= (uint8_t)~M6809_CC_V;
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z, 0u, a, (uint32_t)(a & b));
}

static inline void m6809_bit8(M6809CPU *c, uint8_t a, uint8_t b) {
    (void)m6809_and8(c, a, b);
}

static inline uint8_t m6809_eor8(M6809CPU *c, uint8_t a, uint8_t b) {
    c->cc &= (uint8_t)~M6809_CC_V;
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z, 0u, a, (uint32_t)(a ^ b));
}

static inline uint8_t m6809_or8(M6809CPU *c, uint8_t a, uint8_t b) {
    c->cc &= (uint8_t)~M6809_CC_V;
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z, 0u, a, (uint32_t)(a | b));
}

static inline uint8_t m6809_neg8(M6809CPU *c, uint8_t v) {
    uint32_t r = 0u - (uint32_t)v;
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, 0u, v, r);
}

static inline uint8_t m6809_com8(M6809CPU *c, uint8_t v) {
    uint8_t r = (uint8_t)~v;
    c->cc = (uint8_t)((c->cc & ~M6809_CC_V) | M6809_CC_C);
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z, 0u, r, r);
}

static inline uint8_t m6809_lsr8(M6809CPU *c, uint8_t v) {
    c->cc = (uint8_t)((c->cc & ~M6809_CC_C) | ((v & 1u) ? M6809_CC_C : 0u));
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z, 0u, (uint8_t)(v >> 1), (uint32_t)(v >> 1));
}

static inline uint8_t m6809_ror8(M6809CPU *c, uint8_t v) {
    uint8_t old_c = (uint8_t)(c->cc & M6809_CC_C);
    uint8_t r = (uint8_t)((v >> 1) | (old_c ? 0x80u : 0u));
    c->cc = (uint8_t)((c->cc & ~M6809_CC_C) | ((v & 1u) ? M6809_CC_C : 0u));
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z, 0u, r, r);
}

static inline uint8_t m6809_asr8(M6809CPU *c, uint8_t v) {
    uint8_t r = (uint8_t)(((int8_t)v) >> 1);
    c->cc = (uint8_t)((c->cc & ~M6809_CC_C) | ((v & 1u) ? M6809_CC_C : 0u));
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z, 0u, r, r);
}

static inline uint8_t m6809_asl8(M6809CPU *c, uint8_t v) {
    uint32_t r = (uint32_t)v << 1;
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, v, v, r);
}

static inline uint8_t m6809_rol8(M6809CPU *c, uint8_t v) {
    uint8_t old_c = (uint8_t)(c->cc & M6809_CC_C);
    uint32_t r = ((uint32_t)v << 1) | (old_c ? 1u : 0u);
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, v, v, r);
}

static inline uint8_t m6809_dec8(M6809CPU *c, uint8_t v) {
    uint32_t r = (uint32_t)v - 1u;
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V, v, 1u, r);
}

static inline uint8_t m6809_inc8(M6809CPU *c, uint8_t v) {
    uint32_t r = (uint32_t)v + 1u;
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V, v, 1u, r);
}

static inline void m6809_tst8(M6809CPU *c, uint8_t v) {
    (void)m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V, 0u, v, v);
}

static inline uint8_t m6809_clr8(M6809CPU *c) {
    c->cc = (uint8_t)((c->cc & ~(M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C)) | M6809_CC_Z);
    return 0u;
}

static inline uint8_t m6809_ld8(M6809CPU *c, uint8_t v) {
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V, 0u, v, v);
}

static inline uint16_t m6809_ld16(M6809CPU *c, uint16_t v) {
    return m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V, 0u, v, v);
}

static inline uint8_t m6809_st8(M6809CPU *c, uint8_t v) {
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V, 0u, v, v);
}

static inline uint16_t m6809_st16(M6809CPU *c, uint16_t v) {
    return m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V, 0u, v, v);
}

static inline uint16_t m6809_lea_xy(M6809CPU *c, uint16_t ea) {
    return m6809_set_flags16(c, M6809_CC_Z, 0u, ea, ea);
}

static inline uint16_t m6809_lea_us(M6809CPU *c, uint16_t ea, int is_s) {
    if (is_s) {
        c->lds_encountered = 1u;
    }
    return ea;
}

static inline void m6809_abx(M6809CPU *c) {
    c->x = (uint16_t)(c->x + c->d.b);
}

/* 16-bit single-operand ALU helpers (Konami 052001 / HD6309 native) */
static inline uint16_t m6809_clr16(M6809CPU *c) {
    c->cc = (uint8_t)((c->cc & ~(M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C)) | M6809_CC_Z);
    return 0u;
}

static inline uint16_t m6809_neg16(M6809CPU *c, uint16_t v) {
    uint32_t r = 0u - (uint32_t)v;
    return m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, 0u, v, r);
}

static inline uint16_t m6809_inc16(M6809CPU *c, uint16_t v) {
    uint32_t r = (uint32_t)v + 1u;
    return m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, v, 1u, r);
}

static inline uint16_t m6809_dec16(M6809CPU *c, uint16_t v) {
    uint32_t r = (uint32_t)v - 1u;
    return m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, v, 1u, r);
}

static inline uint16_t m6809_dec16_nzv(M6809CPU *c, uint16_t v) {
    uint32_t r = (uint32_t)v - 1u;
    return m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V, v, 1u, r);
}

static inline uint8_t m6809_dec8_nzv(M6809CPU *c, uint8_t v) {
    uint32_t r = (uint32_t)v - 1u;
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V, v, 1u, r);
}

static inline void m6809_tst16(M6809CPU *c, uint16_t v) {
    (void)m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V, 0u, v, v);
}

static inline uint16_t m6809_lsr16(M6809CPU *c, uint16_t v) {
    c->cc = (uint8_t)((c->cc & ~M6809_CC_C) | ((v & 1u) ? M6809_CC_C : 0u));
    return m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z, 0u, (uint16_t)(v >> 1), (uint32_t)(v >> 1));
}

static inline uint16_t m6809_ror16(M6809CPU *c, uint16_t v) {
    uint8_t old_c = (uint8_t)(c->cc & M6809_CC_C);
    uint16_t r = (uint16_t)((v >> 1) | (old_c ? 0x8000u : 0u));
    c->cc = (uint8_t)((c->cc & ~M6809_CC_C) | ((v & 1u) ? M6809_CC_C : 0u));
    return m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z, 0u, r, r);
}

static inline uint16_t m6809_asr16(M6809CPU *c, uint16_t v) {
    uint16_t r = (uint16_t)(((int16_t)v) >> 1);
    c->cc = (uint8_t)((c->cc & ~M6809_CC_C) | ((v & 1u) ? M6809_CC_C : 0u));
    return m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z, 0u, r, r);
}

static inline uint16_t m6809_asl16(M6809CPU *c, uint16_t v) {
    uint32_t r = (uint32_t)v << 1;
    return m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, v, v, r);
}

static inline uint16_t m6809_rol16(M6809CPU *c, uint16_t v) {
    uint8_t old_c = (uint8_t)(c->cc & M6809_CC_C);
    uint32_t r = ((uint32_t)v << 1) | (old_c ? 1u : 0u);
    return m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, v, v, r);
}

static inline uint8_t m6809_abs8(M6809CPU *c, uint8_t v) {
    uint32_t r = ((int8_t)v >= 0) ? (uint32_t)v : (0u - (uint32_t)v);
    return m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, 0u, v, r);
}

static inline uint16_t m6809_abs16(M6809CPU *c, uint16_t v) {
    uint32_t r = ((int16_t)v >= 0) ? (uint32_t)v : (0u - (uint32_t)v);
    return m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C, 0u, v, r);
}

/* Konami 052001 multi-cycle / special instructions (implemented in m6809rt.c) */
void     m6809_konami_exgtfr(M6809CPU *c, uint8_t param);
void     m6809_konami_lmul(M6809CPU *c);
void     m6809_konami_divx(M6809CPU *c);
void     m6809_konami_move(M6809CPU *c);
void     m6809_konami_bmove(M6809CPU *c);
void     m6809_konami_bset(M6809CPU *c);
void     m6809_konami_bsetw(M6809CPU *c);
uint16_t m6809_lsrdi(M6809CPU *c, uint16_t v, uint8_t count);
uint16_t m6809_rordi(M6809CPU *c, uint16_t v, uint8_t count);
uint16_t m6809_asrdi(M6809CPU *c, uint16_t v, uint8_t count);
uint16_t m6809_asldi(M6809CPU *c, uint16_t v, uint8_t count);
uint16_t m6809_roldi(M6809CPU *c, uint16_t v, uint8_t count);

static inline void m6809_sex(M6809CPU *c) {
    uint16_t r = (uint16_t)(int16_t)(int8_t)c->d.b;
    c->d.d = m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z, 0u, r, r);
}

static inline void m6809_mul(M6809CPU *c) {
    uint16_t r = (uint16_t)((uint16_t)c->d.a * (uint16_t)c->d.b);
    c->d.d = m6809_set_flags16(c, M6809_CC_Z, 0u, r, r);
    if (r & 0x0080u) {
        c->cc |= M6809_CC_C;
    } else {
        c->cc &= (uint8_t)~M6809_CC_C;
    }
}

static inline void m6809_daa(M6809CPU *c) {
    uint16_t cf = 0u;
    uint8_t msn = (uint8_t)(c->d.a & 0xF0u);
    uint8_t lsn = (uint8_t)(c->d.a & 0x0Fu);
    if (lsn > 0x09u || (c->cc & M6809_CC_H)) cf |= 0x06u;
    if (msn > 0x80u && lsn > 0x09u)          cf |= 0x60u;
    if (msn > 0x90u || (c->cc & M6809_CC_C)) cf |= 0x60u;
    uint16_t t = (uint16_t)(c->d.a + cf);
    c->cc &= (uint8_t)~M6809_CC_V;
    if (t & 0x0100u) {
        c->cc |= M6809_CC_C;
    }
    c->d.a = m6809_set_flags8(c, M6809_CC_N | M6809_CC_Z, 0u, (uint8_t)t, (uint8_t)t);
}

/* Branch condition predicates (exact MAME m6809.h:266-272) */
static inline int m6809_cc_hi(const M6809CPU *c) { return !(c->cc & (M6809_CC_Z | M6809_CC_C)); }
static inline int m6809_cc_ls(const M6809CPU *c) { return  (c->cc & (M6809_CC_Z | M6809_CC_C)) != 0; }
static inline int m6809_cc_cc(const M6809CPU *c) { return !(c->cc & M6809_CC_C); }
static inline int m6809_cc_cs(const M6809CPU *c) { return  (c->cc & M6809_CC_C) != 0; }
static inline int m6809_cc_ne(const M6809CPU *c) { return !(c->cc & M6809_CC_Z); }
static inline int m6809_cc_eq(const M6809CPU *c) { return  (c->cc & M6809_CC_Z) != 0; }
static inline int m6809_cc_vc(const M6809CPU *c) { return !(c->cc & M6809_CC_V); }
static inline int m6809_cc_vs(const M6809CPU *c) { return  (c->cc & M6809_CC_V) != 0; }
static inline int m6809_cc_pl(const M6809CPU *c) { return !(c->cc & M6809_CC_N); }
static inline int m6809_cc_mi(const M6809CPU *c) { return  (c->cc & M6809_CC_N) != 0; }
static inline int m6809_cc_ge(const M6809CPU *c) { return ((c->cc & M6809_CC_N) != 0) == ((c->cc & M6809_CC_V) != 0); }
static inline int m6809_cc_lt(const M6809CPU *c) { return ((c->cc & M6809_CC_N) != 0) != ((c->cc & M6809_CC_V) != 0); }
static inline int m6809_cc_gt(const M6809CPU *c) { return m6809_cc_ge(c) && !(c->cc & M6809_CC_Z); }
static inline int m6809_cc_le(const M6809CPU *c) { return !m6809_cc_gt(c); }

/* Complex multi-cycle instructions & interrupt dispatch (implemented in m6809rt.c) */
void     m6809_tfr(M6809CPU *c, uint8_t postbyte);
void     m6809_exg(M6809CPU *c, uint8_t postbyte);
uint32_t m6809_push_regs(M6809CPU *c, uint16_t *sp, uint8_t mask, int is_s);
uint32_t m6809_pull_regs(M6809CPU *c, uint16_t *sp, uint8_t mask, int is_s);
uint32_t m6809_rti(M6809CPU *c);
uint32_t m6809_swi(M6809CPU *c);
uint32_t m6809_swi2(M6809CPU *c);
uint32_t m6809_swi3(M6809CPU *c);
uint32_t m6809_cwai(M6809CPU *c, uint8_t imm);
int      m6809_check_irq(M6809CPU *c);

#ifdef __cplusplus
}
#endif

#endif /* ARCADE_M6809RT_H */

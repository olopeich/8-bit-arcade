#ifndef ARCADE_S2650RT_H
#define ARCADE_S2650RT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Signetics 2650 runtime helpers (BSD-3-Clause).
 * Reference specification: MAME src/devices/cpu/s2650/s2650.cpp.
 */

/* Address masks (15-bit program space, four 8 KB pages) */
#define S2650_PMSK 0x1FFFu
#define S2650_PLEN 0x2000u
#define S2650_PAGE 0x6000u
#define S2650_AMSK 0x7FFFu

/* Processor Status Lower (PSL) bits */
#define S2650_PSL_C   0x01u /* Carry / inverted borrow */
#define S2650_PSL_COM 0x02u /* Compare: 0=signed 2's comp, 1=unsigned binary */
#define S2650_PSL_OVF 0x04u /* 2's complement overflow */
#define S2650_PSL_WC  0x08u /* With Carry (arithmetic & rotate) */
#define S2650_PSL_RS  0x10u /* Register Set select (0: R1-R3, 1: R4-R6) */
#define S2650_PSL_IDC 0x20u /* Inter-digit carry (bit 3 -> bit 4) */
#define S2650_PSL_CC  0xC0u /* Condition code (00=Z, 01=P, 10=M) */

/* Processor Status Upper (PSU) bits */
#define S2650_PSU_SP    0x07u /* 3-bit hardware return-address stack pointer */
#define S2650_PSU_PSU34 0x18u /* Unused bits (always 0) */
#define S2650_PSU_II    0x20u /* Interrupt inhibit (1=masked) */
#define S2650_PSU_FO    0x40u /* Flag output pin */
#define S2650_PSU_SI    0x80u /* Sense input pin */

/* Non-extended I/O ports (AS_DATA) */
#define S2650_CTRL_PORT 0u
#define S2650_DATA_PORT 1u

/* 256-byte page access flags (128 pages = 32 KB) */
#define S2650_PAGE_ROM        0u
#define S2650_PAGE_RAM        1u
#define S2650_PAGE_RAM_NOTIFY 2u
#define S2650_PAGE_HW         3u

typedef struct S2650CPU S2650CPU;

typedef uint8_t (*S2650ReadCb)(S2650CPU *c, uint16_t addr);
typedef void    (*S2650WriteCb)(S2650CPU *c, uint16_t addr, uint8_t val);
typedef uint8_t (*S2650PortReadCb)(S2650CPU *c, uint8_t port);
typedef void    (*S2650PortWriteCb)(S2650CPU *c, uint8_t port, uint8_t val);
typedef int     (*S2650SenseCb)(S2650CPU *c);
typedef void    (*S2650FlagCb)(S2650CPU *c, int state);
typedef uint8_t (*S2650IntAckCb)(S2650CPU *c);

struct S2650CPU {
    /* Architectural registers: r[0]=R0, r[1..3]=active bank, r[4..6]=alt bank */
    uint8_t  r[7];
    uint16_t ras[8]; /* 8-level hardware return-address stack */
    uint16_t pc;     /* 15-bit program counter (page | iar) */
    uint8_t  psu;
    uint8_t  psl;
    uint8_t  halted;
    uint8_t  irq_line;

    /* Execution timing */
    uint64_t cycles;

    /* 32 KB address space & per-256-byte-page dispatch flags */
    uint8_t  mem[0x8000];
    uint8_t  page_r_flags[128];
    uint8_t  page_w_flags[128];

    /* Bus & pin callbacks */
    S2650ReadCb      hw_read;
    S2650WriteCb     hw_write;
    S2650PortReadCb  io_read;
    S2650PortWriteCb io_write;
    S2650PortReadCb  data_read;
    S2650PortWriteCb data_write;
    S2650SenseCb     sense_read;
    S2650FlagCb      flag_write;
    S2650IntAckCb    intack;
    void            *hw_ctx;

    /* Runtime stop & missing jump-target tracking */
    int         stop;
    int         missing_hit;
    uint16_t    missing_pc;
    uint16_t    missing_from;
    uint16_t    last_pc;
    const char *missing_path;
};

/* Lifecycle, mapping, interrupts & diagnostics */
void s2650_reset(S2650CPU *c);
void s2650_map_pages(S2650CPU *c, uint8_t first_page, uint8_t last_page,
                     uint8_t r_flag, uint8_t w_flag);
void s2650_set_irq(S2650CPU *c, int asserted);
int  s2650_take_irq(S2650CPU *c);
void s2650_log_missing(S2650CPU *c, uint16_t pc, uint16_t from_pc);

/* Register-set swap helper */
static inline void s2650_swap_regs(S2650CPU *c) {
    uint8_t t;
    t = c->r[1]; c->r[1] = c->r[4]; c->r[4] = t;
    t = c->r[2]; c->r[2] = c->r[5]; c->r[5] = t;
    t = c->r[3]; c->r[3] = c->r[6]; c->r[6] = t;
}

/* PSU / PSL helpers */
static inline void s2650_set_psu(S2650CPU *c, uint8_t new_val) {
    uint8_t old = c->psu;
    c->psu = new_val;
    if (((new_val ^ old) & S2650_PSU_FO) && c->flag_write) {
        c->flag_write(c, (new_val & S2650_PSU_FO) ? 1 : 0);
    }
}

static inline uint8_t s2650_get_psu(S2650CPU *c) {
    if (c->sense_read) {
        if (c->sense_read(c)) {
            c->psu |= S2650_PSU_SI;
        } else {
            c->psu &= (uint8_t)~S2650_PSU_SI;
        }
    }
    return c->psu;
}

static inline void s2650_set_cc(S2650CPU *c, uint8_t val) {
    uint8_t cc = (val == 0u) ? 0x00u : ((val & 0x80u) ? 0x80u : 0x40u);
    c->psl = (uint8_t)((c->psl & ~S2650_PSL_CC) | cc);
}

static inline void s2650_cpsu(S2650CPU *c, uint8_t mask) {
    s2650_set_psu(c, (uint8_t)(c->psu & ~(mask & ~S2650_PSU_SI)));
}

static inline void s2650_ppsu(S2650CPU *c, uint8_t mask) {
    uint8_t m = (uint8_t)(mask & ~(S2650_PSU_PSU34 | S2650_PSU_SI));
    s2650_set_psu(c, (uint8_t)(c->psu | m));
}

static inline void s2650_lpsu(S2650CPU *c, uint8_t val) {
    uint8_t masked = (uint8_t)(val & ~(S2650_PSU_PSU34 | S2650_PSU_SI));
    s2650_set_psu(c, (uint8_t)(masked | (c->psu & S2650_PSU_SI)));
}

static inline void s2650_cpsl(S2650CPU *c, uint8_t mask) {
    if ((mask & S2650_PSL_RS) && (c->psl & S2650_PSL_RS)) {
        s2650_swap_regs(c);
    }
    c->psl = (uint8_t)(c->psl & ~mask);
}

static inline void s2650_ppsl(S2650CPU *c, uint8_t mask) {
    if ((mask & S2650_PSL_RS) && !(c->psl & S2650_PSL_RS)) {
        s2650_swap_regs(c);
    }
    c->psl = (uint8_t)(c->psl | mask);
}

static inline void s2650_lpsl(S2650CPU *c, uint8_t val) {
    if ((c->psl ^ val) & S2650_PSL_RS) {
        s2650_swap_regs(c);
    }
    c->psl = val;
}

static inline void s2650_tpsu(S2650CPU *c, uint8_t mask) {
    uint8_t rpsu = s2650_get_psu(c);
    c->psl &= (uint8_t)~S2650_PSL_CC;
    if ((rpsu & mask) != mask) {
        c->psl |= 0x80u;
    }
}

static inline void s2650_tpsl(S2650CPU *c, uint8_t mask) {
    c->psl &= (uint8_t)~S2650_PSL_CC;
    if ((c->psl & mask) != mask) {
        c->psl |= 0x80u;
    }
}

static inline void s2650_tmi(S2650CPU *c, uint8_t val, uint8_t mask) {
    c->psl &= (uint8_t)~S2650_PSL_CC;
    if ((val & mask) != mask) {
        c->psl |= 0x80u;
    }
}

/* Hardware Return Address Stack (8 levels) */
static inline void s2650_push_ras(S2650CPU *c, uint16_t ret_pc) {
    uint8_t sp = (uint8_t)((c->psu + 1u) & S2650_PSU_SP);
    c->psu = (uint8_t)((c->psu & ~S2650_PSU_SP) | sp);
    c->ras[sp] = (uint16_t)(ret_pc & S2650_AMSK);
}

static inline uint16_t s2650_pop_ras(S2650CPU *c) {
    uint8_t sp = (uint8_t)(c->psu & S2650_PSU_SP);
    uint16_t ret = c->ras[sp];
    c->psu = (uint8_t)((c->psu & ~S2650_PSU_SP) | ((sp - 1u) & S2650_PSU_SP));
    return ret;
}

/* Memory helpers (15-bit program space, big-endian indirect pointers) */
static inline uint8_t s2650_r8(S2650CPU *c, uint16_t addr) {
    uint16_t a = (uint16_t)(addr & S2650_AMSK);
    uint8_t fl = c->page_r_flags[a >> 8];
    if (fl != S2650_PAGE_HW) {
        return c->mem[a];
    }
    return c->hw_read ? c->hw_read(c, a) : 0xFFu;
}

static inline void s2650_w8(S2650CPU *c, uint16_t addr, uint8_t val) {
    uint16_t a = (uint16_t)(addr & S2650_AMSK);
    uint8_t fl = c->page_w_flags[a >> 8];
    if (fl == S2650_PAGE_RAM) {
        c->mem[a] = val;
    } else if (fl == S2650_PAGE_RAM_NOTIFY) {
        c->mem[a] = val;
        if (c->hw_write) {
            c->hw_write(c, a, val);
        }
    } else if (fl == S2650_PAGE_HW) {
        if (c->hw_write) {
            c->hw_write(c, a, val);
        }
    }
}

/* Indirect 15-bit big-endian pointer read with 8 KB page wrap (+6 cycles) */
static inline uint16_t s2650_r15_ind(S2650CPU *c, uint16_t addr) {
    uint16_t a1 = (uint16_t)(addr & S2650_AMSK);
    uint16_t a2 = (uint16_t)((a1 & S2650_PAGE) | ((a1 + 1u) & S2650_PMSK));
    uint8_t hi;
    uint8_t lo;
    c->cycles += 6u;
    hi = s2650_r8(c, a1);
    lo = s2650_r8(c, a2);
    return (uint16_t)((((uint16_t)hi << 8) | (uint16_t)lo) & S2650_AMSK);
}

/* Absolute data effective address (with optional indirect and indexing).
 * Note: index_mode is (hr >> 5) & 3: 0=none, 1=auto-inc, 2=auto-dec, 3=indexed.
 * When index_mode != 0, caller uses R0 as the data register!
 */
static inline uint16_t s2650_abs_ea(S2650CPU *c, uint16_t page, uint16_t raw13,
                                    int indirect, int index_mode, int reg_idx) {
    uint16_t ea = (uint16_t)((page & S2650_PAGE) | (raw13 & S2650_PMSK));
    if (indirect) {
        ea = s2650_r15_ind(c, ea);
    }
    if (index_mode == 1) {
        c->r[reg_idx] = (uint8_t)(c->r[reg_idx] + 1u);
        ea = (uint16_t)((ea & S2650_PAGE) | ((ea + c->r[reg_idx]) & S2650_PMSK));
    } else if (index_mode == 2) {
        c->r[reg_idx] = (uint8_t)(c->r[reg_idx] - 1u);
        ea = (uint16_t)((ea & S2650_PAGE) | ((ea + c->r[reg_idx]) & S2650_PMSK));
    } else if (index_mode == 3) {
        ea = (uint16_t)((ea & S2650_PAGE) | ((ea + c->r[reg_idx]) & S2650_PMSK));
    }
    return ea;
}

/* I/O port helpers */
static inline uint8_t s2650_io_r(S2650CPU *c, uint8_t port) {
    return c->io_read ? c->io_read(c, port) : 0xFFu;
}

static inline void s2650_io_w(S2650CPU *c, uint8_t port, uint8_t val) {
    if (c->io_write) {
        c->io_write(c, port, val);
    }
}

static inline uint8_t s2650_data_r(S2650CPU *c, uint8_t port) {
    return c->data_read ? c->data_read(c, port) : 0xFFu;
}

static inline void s2650_data_w(S2650CPU *c, uint8_t port, uint8_t val) {
    if (c->data_write) {
        c->data_write(c, port, val);
    }
}

/* ALU helpers (exact match to MAME s2650.cpp) */
static inline void s2650_add(S2650CPU *c, uint8_t *dst, uint8_t src) {
    uint8_t before = *dst;
    uint16_t cin = (uint16_t)((c->psl >> 3) & c->psl & S2650_PSL_C);
    uint16_t res = (uint16_t)before + (uint16_t)src + cin;
    uint8_t out = (uint8_t)(res & 0xFFu);
    c->psl &= (uint8_t)~(S2650_PSL_C | S2650_PSL_OVF | S2650_PSL_IDC);
    if (res & 0x100u) {
        c->psl |= S2650_PSL_C;
    }
    if ((out ^ before ^ src) & 0x10u) {
        c->psl |= S2650_PSL_IDC;
    }
    if ((before ^ out) & (src ^ out) & 0x80u) {
        c->psl |= S2650_PSL_OVF;
    }
    *dst = out;
    s2650_set_cc(c, out);
}

static inline void s2650_sub(S2650CPU *c, uint8_t *dst, uint8_t src) {
    uint8_t before = *dst;
    uint16_t bin = (uint16_t)((c->psl >> 3) & (c->psl ^ S2650_PSL_C) & S2650_PSL_C);
    uint16_t res = (uint16_t)before - (uint16_t)src - bin;
    uint8_t out = (uint8_t)(res & 0xFFu);
    c->psl &= (uint8_t)~(S2650_PSL_C | S2650_PSL_OVF | S2650_PSL_IDC);
    if ((res & 0x100u) == 0u) {
        c->psl |= S2650_PSL_C; /* Inverted borrow: C=1 means no borrow */
    }
    if ((~(out ^ before ^ src)) & 0x10u) {
        c->psl |= S2650_PSL_IDC;
    }
    if ((before ^ src) & (before ^ out) & 0x80u) {
        c->psl |= S2650_PSL_OVF;
    }
    *dst = out;
    s2650_set_cc(c, out);
}

static inline void s2650_com(S2650CPU *c, uint8_t a, uint8_t b) {
    int16_t res;
    c->psl &= (uint8_t)~S2650_PSL_CC;
    if (c->psl & S2650_PSL_COM) {
        res = (int16_t)((int)a - (int)b);
    } else {
        res = (int16_t)((int)(int8_t)a - (int)(int8_t)b);
    }
    if (res < 0) {
        c->psl |= 0x80u;
    } else if (res > 0) {
        c->psl |= 0x40u;
    }
}

static inline void s2650_dar(S2650CPU *c, uint8_t *dst) {
    uint8_t v = *dst;
    if ((c->psl & S2650_PSL_C) == 0u) {
        v = (uint8_t)(v + 0xA0u);
    }
    if ((c->psl & S2650_PSL_IDC) == 0u) {
        v = (uint8_t)((v & 0xF0u) | ((v + 0x0Au) & 0x0Fu));
    }
    *dst = v;
}

static inline void s2650_rrl(S2650CPU *c, uint8_t *dst) {
    uint8_t before = *dst;
    uint8_t out;
    if (c->psl & S2650_PSL_WC) {
        uint8_t cin = (uint8_t)(c->psl & S2650_PSL_C);
        c->psl &= (uint8_t)~(S2650_PSL_C | S2650_PSL_IDC);
        out = (uint8_t)((before << 1) | cin);
        c->psl |= (uint8_t)((before >> 7) | (out & S2650_PSL_IDC));
    } else {
        out = (uint8_t)((before << 1) | (before >> 7));
    }
    *dst = out;
    s2650_set_cc(c, out);
    c->psl = (uint8_t)((c->psl & ~S2650_PSL_OVF) | (((out ^ before) >> 5) & S2650_PSL_OVF));
}

static inline void s2650_rrr(S2650CPU *c, uint8_t *dst) {
    uint8_t before = *dst;
    uint8_t out;
    if (c->psl & S2650_PSL_WC) {
        uint8_t cin = (uint8_t)(c->psl & S2650_PSL_C);
        c->psl &= (uint8_t)~(S2650_PSL_C | S2650_PSL_IDC);
        out = (uint8_t)((before >> 1) | (cin << 7));
        c->psl |= (uint8_t)((before & S2650_PSL_C) | (out & S2650_PSL_IDC));
    } else {
        out = (uint8_t)((before >> 1) | (before << 7));
    }
    *dst = out;
    s2650_set_cc(c, out);
    c->psl = (uint8_t)((c->psl & ~S2650_PSL_OVF) | (((out ^ before) >> 5) & S2650_PSL_OVF));
}

#ifdef __cplusplus
}
#endif

#endif /* ARCADE_S2650RT_H */

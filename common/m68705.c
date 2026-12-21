#include "m68705.h"

#include <string.h>

/* HMOS 6805 cycle counts (illegal opcodes consume 4 cycles to avoid stalling). */
static const uint8_t s_hmos_cycles[256] = {
    /*      0   1   2   3   4   5   6   7   8   9   A   B   C   D   E   F */
    /*0*/  10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
    /*1*/   7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,
    /*2*/   4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,
    /*3*/   6,  4,  4,  6,  6,  4,  6,  6,  6,  6,  6,  4,  6,  6,  4,  6,
    /*4*/   4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,
    /*5*/   4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,
    /*6*/   7,  4,  4,  7,  7,  4,  7,  7,  7,  7,  7,  4,  7,  7,  4,  7,
    /*7*/   6,  4,  4,  6,  6,  4,  6,  6,  6,  6,  6,  4,  6,  6,  4,  6,
    /*8*/   9,  6,  4, 11,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,
    /*9*/   4,  4,  4,  4,  4,  4,  4,  2,  2,  2,  2,  2,  2,  2,  4,  2,
    /*A*/   2,  2,  2,  2,  2,  2,  2,  4,  2,  2,  2,  2,  4,  8,  2,  4,
    /*B*/   4,  4,  4,  4,  4,  4,  4,  5,  4,  4,  4,  4,  3,  7,  4,  5,
    /*C*/   5,  5,  5,  5,  5,  5,  5,  6,  5,  5,  5,  5,  4,  8,  5,  6,
    /*D*/   6,  6,  6,  6,  6,  6,  6,  7,  6,  6,  6,  6,  5,  9,  6,  7,
    /*E*/   5,  5,  5,  5,  5,  5,  5,  6,  5,  5,  5,  5,  4,  8,  5,  6,
    /*F*/   4,  4,  4,  4,  4,  4,  4,  5,  4,  4,  4,  4,  3,  7,  4,  5
};

#define M68705_ADDR_MASK 0x7FFu
#define M68705_SP_FLOOR  0x60u
#define M68705_SP_MASK   0x7Fu

#define TCR_PS  0x07u
#define TCR_PSC 0x08u
#define TCR_TIE 0x10u
#define TCR_TIN 0x20u
#define TCR_TIM 0x40u
#define TCR_TIR 0x80u

#define MOR_PS   0x07u
#define MOR_TIE  0x10u
#define MOR_CLS  0x20u
#define MOR_TOPT 0x40u

static inline uint8_t port_mask(int port) {
    return (port == M68705_PORT_C) ? 0xF0u : 0x00u;
}

static void port_cb_w(M68705 *m, int port) {
    if (!m->port_w_cb) {
        return;
    }
    uint8_t out_data = (uint8_t)(m->port_latch[port] | (uint8_t)~m->port_ddr[port]);
    uint8_t out_mask = (port == M68705_PORT_A)
        ? (uint8_t)((uint8_t)~m->port_latch[0] & m->port_ddr[0])
        : m->port_ddr[port];
    m->port_w_cb(m->cb_ctx, port, out_data, out_mask);
}

static uint8_t port_r(M68705 *m, int port) {
    uint8_t mask = port_mask(port);
    if (m->port_r_cb) {
        m->port_input[port] = (uint8_t)(m->port_r_cb(m->cb_ctx, port) & (uint8_t)~mask);
    }
    return (uint8_t)(mask | (m->port_latch[port] & m->port_ddr[port]) |
                     (m->port_input[port] & (uint8_t)~m->port_ddr[port]));
}

static void port_latch_w(M68705 *m, int port, uint8_t data) {
    uint8_t mask = port_mask(port);
    data = (uint8_t)(data & (uint8_t)~mask);
    uint8_t diff = (uint8_t)(m->port_latch[port] ^ data);
    m->port_latch[port] = data;
    if (diff & m->port_ddr[port]) {
        port_cb_w(m, port);
    }
}

static void port_ddr_w(M68705 *m, int port, uint8_t data) {
    uint8_t mask = port_mask(port);
    data = (uint8_t)(data & (uint8_t)~mask);
    if (data != m->port_ddr[port]) {
        m->port_ddr[port] = data;
        port_cb_w(m, port);
    }
}

static void set_timer_irq(M68705 *m, int asserted) {
    uint8_t st = asserted ? 1u : 0u;
    m->timer_irq_line = st;
    if (st) {
        m->pending_interrupts |= 0x02u;
    } else {
        m->pending_interrupts &= (uint8_t)~0x02u;
    }
}

static uint8_t tcr_r(const M68705 *m) {
    return m->timer_mor_mode ? (uint8_t)(m->tcr | TCR_PSC) : (uint8_t)(m->tcr & (uint8_t)~TCR_PSC);
}

static void tcr_w(M68705 *m, uint8_t data) {
    if (m->timer_mor_mode) {
        data |= TCR_TIE;
    } else {
        m->timer_divisor = (uint8_t)(data & TCR_PS);
        m->timer_source  = (uint8_t)((data & (TCR_TIN | TCR_TIE)) >> 4);
    }
    if (data & TCR_PSC) {
        m->prescale = 0u;
    }
    m->tcr = (uint8_t)((m->tcr & (data & TCR_TIR)) | (data & (uint8_t)~(TCR_TIR | TCR_PSC)));
    set_timer_irq(m, (m->tcr & TCR_TIR) && !(m->tcr & TCR_TIM));
}

static void timer_update(M68705 *m, unsigned count) {
    if (m->timer_source == 2u || (m->timer_source == 1u && !m->timer_pin)) {
        return;
    }
    unsigned ps_mask = (1u << m->timer_divisor) - 1u;
    unsigned ps = (m->prescale & ps_mask) + ((m->timer_source == 3u) ? m->timer_edges : count);
    unsigned decrements = ps >> m->timer_divisor;
    int trig = ((m->tdr ? (unsigned)m->tdr : 256u) <= decrements);

    m->prescale = (uint8_t)(ps & 0x7Fu);
    m->tdr = (uint8_t)(m->tdr - decrements);
    m->timer_edges = 0u;

    if (trig) {
        m->tcr |= TCR_TIR;
        if (!(m->tcr & TCR_TIM)) {
            set_timer_irq(m, 1);
        }
    }
}

static uint8_t rd8(M68705 *m, uint16_t addr) {
    addr &= M68705_ADDR_MASK;
    if (addr >= 0x80u) {
        return m->rom[addr];
    }
    if (addr >= 0x10u) {
        return m->ram[addr - 0x10u];
    }
    switch (addr) {
        case 0x00u: return port_r(m, M68705_PORT_A);
        case 0x01u: return port_r(m, M68705_PORT_B);
        case 0x02u: return port_r(m, M68705_PORT_C);
        case 0x08u: return m->tdr;
        case 0x09u: return tcr_r(m);
        case 0x0Bu: return m->pcr;
        default:    return 0xFFu;
    }
}

static void wr8(M68705 *m, uint16_t addr, uint8_t data) {
    addr &= M68705_ADDR_MASK;
    if (addr >= 0x80u) {
        return; /* EPROM ignored in normal run mode */
    }
    if (addr >= 0x10u) {
        m->ram[addr - 0x10u] = data;
        return;
    }
    switch (addr) {
        case 0x00u: port_latch_w(m, M68705_PORT_A, data); break;
        case 0x01u: port_latch_w(m, M68705_PORT_B, data); break;
        case 0x02u: port_latch_w(m, M68705_PORT_C, data); break;
        case 0x04u: port_ddr_w(m, M68705_PORT_A, data); break;
        case 0x05u: port_ddr_w(m, M68705_PORT_B, data); break;
        case 0x06u: port_ddr_w(m, M68705_PORT_C, data); break;
        case 0x08u: m->tdr = data; break;
        case 0x09u: tcr_w(m, data); break;
        case 0x0Bu:
            data |= (uint8_t)((data & 0x01u) << 1);
            m->pcr = (uint8_t)((m->pcr & 0xFCu) | (data & 0x03u));
            break;
        default:
            break;
    }
}

static uint16_t rd16(M68705 *m, uint16_t addr) {
    uint8_t hi = rd8(m, addr);
    uint8_t lo = rd8(m, (uint16_t)(addr + 1u));
    return (uint16_t)(((uint16_t)hi << 8) | lo);
}

static inline uint8_t fetch8(M68705 *m) {
    uint8_t v = rd8(m, m->pc);
    m->pc = (uint16_t)((m->pc + 1u) & M68705_ADDR_MASK);
    return v;
}

static inline uint16_t fetch16(M68705 *m) {
    uint8_t hi = fetch8(m);
    uint8_t lo = fetch8(m);
    return (uint16_t)(((uint16_t)hi << 8) | lo);
}

static inline void push8(M68705 *m, uint8_t b) {
    wr8(m, m->sp, b);
    m->sp = (m->sp <= M68705_SP_FLOOR) ? M68705_SP_MASK : (uint8_t)(m->sp - 1u);
}

static inline void push16(M68705 *m, uint16_t w) {
    push8(m, (uint8_t)(w & 0xFFu));
    push8(m, (uint8_t)(w >> 8));
}

static inline uint8_t pull8(M68705 *m) {
    m->sp = (m->sp >= M68705_SP_MASK) ? M68705_SP_FLOOR : (uint8_t)(m->sp + 1u);
    return rd8(m, m->sp);
}

static inline uint16_t pull16(M68705 *m) {
    uint8_t hi = pull8(m);
    uint8_t lo = pull8(m);
    return (uint16_t)((((uint16_t)hi << 8) | lo) & M68705_ADDR_MASK);
}

/* Flag helpers matching MAME m6805.h:150-164 */
static inline void set_z8(M68705 *m, uint8_t a) {
    if (a == 0u) {
        m->cc |= M68705_CC_Z;
    }
}

static inline void set_n8(M68705 *m, uint8_t a) {
    m->cc |= (uint8_t)((a & 0x80u) >> 5);
}

static inline void set_nz8(M68705 *m, uint8_t a) {
    m->cc &= (uint8_t)~(M68705_CC_N | M68705_CC_Z);
    set_n8(m, a);
    set_z8(m, a);
}

static inline void set_nzc8(M68705 *m, uint16_t r) {
    m->cc &= (uint8_t)~(M68705_CC_N | M68705_CC_Z | M68705_CC_C);
    set_n8(m, (uint8_t)r);
    set_z8(m, (uint8_t)r);
    m->cc |= (uint8_t)((r >> 8) & 1u);
}

static inline void set_hnzc8(M68705 *m, uint8_t a, uint8_t b, uint16_t r) {
    m->cc &= (uint8_t)~(M68705_CC_H | M68705_CC_N | M68705_CC_Z | M68705_CC_C);
    m->cc |= (uint8_t)((a ^ b ^ (uint8_t)r) & M68705_CC_H);
    set_n8(m, (uint8_t)r);
    set_z8(m, (uint8_t)r);
    m->cc |= (uint8_t)((r >> 8) & 1u);
}

static uint8_t do_rmw_op(M68705 *m, uint8_t low_nib, uint8_t v) {
    switch (low_nib) {
        case 0x0u: { /* NEG */
            uint16_t r = (uint16_t)(0u - (uint16_t)v);
            set_nzc8(m, r);
            return (uint8_t)r;
        }
        case 0x3u: { /* COM */
            uint8_t r = (uint8_t)~v;
            set_nz8(m, r);
            m->cc |= M68705_CC_C;
            return r;
        }
        case 0x4u: { /* LSR */
            m->cc &= (uint8_t)~(M68705_CC_N | M68705_CC_Z | M68705_CC_C);
            m->cc |= (uint8_t)(v & 1u);
            uint8_t r = (uint8_t)(v >> 1);
            set_z8(m, r);
            return r;
        }
        case 0x6u: { /* ROR */
            uint8_t c_in = (uint8_t)((m->cc & M68705_CC_C) << 7);
            m->cc &= (uint8_t)~(M68705_CC_N | M68705_CC_Z | M68705_CC_C);
            m->cc |= (uint8_t)(v & 1u);
            uint8_t r = (uint8_t)(c_in | (v >> 1));
            set_n8(m, r);
            set_z8(m, r);
            return r;
        }
        case 0x7u: { /* ASR */
            m->cc &= (uint8_t)~(M68705_CC_N | M68705_CC_Z | M68705_CC_C);
            m->cc |= (uint8_t)(v & 1u);
            uint8_t r = (uint8_t)((v & 0x80u) | (v >> 1));
            set_n8(m, r);
            set_z8(m, r);
            return r;
        }
        case 0x8u: { /* LSL */
            uint16_t r = (uint16_t)((uint16_t)v << 1);
            set_nzc8(m, r);
            return (uint8_t)r;
        }
        case 0x9u: { /* ROL */
            uint16_t r = (uint16_t)((m->cc & M68705_CC_C) | ((uint16_t)v << 1));
            set_nzc8(m, r);
            return (uint8_t)r;
        }
        case 0xAu: { /* DEC */
            uint8_t r = (uint8_t)(v - 1u);
            set_nz8(m, r);
            return r;
        }
        case 0xCu: { /* INC */
            uint8_t r = (uint8_t)(v + 1u);
            set_nz8(m, r);
            return r;
        }
        case 0xDu: { /* TST */
            set_nz8(m, v);
            return v;
        }
        case 0xFu: { /* CLR */
            m->cc &= (uint8_t)~(M68705_CC_N | M68705_CC_Z);
            m->cc |= M68705_CC_Z;
            return 0u;
        }
        default:
            return v;
    }
}

void m68705_init(M68705 *m, const uint8_t rom[0x800],
                 M68705PortReadCb r_cb, M68705PortWriteCb w_cb, void *cb_ctx) {
    memset(m, 0, sizeof(*m));
    if (rom) {
        memcpy(m->rom, rom, 0x800u);
    }
    m->port_r_cb = r_cb;
    m->port_w_cb = w_cb;
    m->cb_ctx = cb_ctx;

    for (int i = 0; i < 3; i++) {
        m->port_input[i] = 0xFFu;
        m->port_latch[i] = 0xFFu;
        m->port_ddr[i] = 0x00u;
    }
    m->pcr = 0xFFu;
    m->timer_pin = 1u;

    uint8_t mor = m->rom[0x784u];
    if (mor & MOR_TOPT) {
        m->timer_mor_mode = 1u;
        m->timer_divisor = (uint8_t)(mor & MOR_PS);
        m->timer_source  = (uint8_t)((mor & (MOR_CLS | MOR_TIE)) >> 4);
    } else {
        m->timer_mor_mode = 0u;
        m->timer_divisor = 7u;
        m->timer_source  = 0u;
    }

    m68705_reset(m);
}

void m68705_reset(M68705 *m) {
    m->sp = M68705_SP_MASK;
    m->a = 0u;
    m->x = 0u;
    m->cc = M68705_CC_I;
    m->pending_interrupts = 0u;
    m->timer_irq_line = 0u;

    port_ddr_w(m, M68705_PORT_A, 0x00u);
    port_ddr_w(m, M68705_PORT_B, 0x00u);
    port_ddr_w(m, M68705_PORT_C, 0x00u);

    m->timer_edges = 0u;
    m->prescale = 0x7Fu;
    m->tdr = 0xFFu;
    m->tcr = 0x7Fu;
    m->pcr |= 0xFBu;

    m->pc = (uint16_t)(rd16(m, M68705_VEC_RESET) & M68705_ADDR_MASK);
}

void m68705_set_reset(M68705 *m, int asserted) {
    uint8_t st = asserted ? 1u : 0u;
    if (st) {
        m->in_reset = 1u;
        m68705_reset(m);
    } else if (m->in_reset) {
        m->in_reset = 0u;
        m68705_reset(m);
    }
}

void m68705_set_irq(M68705 *m, int asserted) {
    uint8_t st = asserted ? 1u : 0u;
    if (m->irq_line != st) {
        m->irq_line = st;
        if (st) {
            m->pending_interrupts |= 0x01u; /* /INT is edge-latched */
        }
    }
}

void m68705_set_port_input(M68705 *m, int port, uint8_t val) {
    if (port >= 0 && port < 3) {
        m->port_input[port] = (uint8_t)(val & (uint8_t)~port_mask(port));
    }
}

int m68705_step(M68705 *m) {
    if (m->in_reset) {
        m->cycles += 1u;
        return 1;
    }

    m->sp = (uint8_t)((m->sp & M68705_SP_MASK) | M68705_SP_FLOOR);

    /* Service pending interrupts before fetching the next opcode */
    if ((m->pending_interrupts & 0x03u) && !(m->cc & M68705_CC_I)) {
        push16(m, m->pc);
        push8(m, m->x);
        push8(m, m->a);
        push8(m, m->cc);
        m->cc |= M68705_CC_I;

        if (m->pending_interrupts & 0x01u) {
            m->pending_interrupts &= (uint8_t)~0x01u;
            m->pc = (uint16_t)(rd16(m, M68705_VEC_INT) & M68705_ADDR_MASK);
        } else {
            m->pc = (uint16_t)(rd16(m, M68705_VEC_TIMER) & M68705_ADDR_MASK);
        }
        m->cycles += 11u;
        timer_update(m, 11u);
        return 11;
    }

    uint8_t op = fetch8(m);
    uint8_t cyc = s_hmos_cycles[op];

    switch (op >> 4) {
        case 0x0u: { /* BRSET / BRCLR direct, rel */
            unsigned bit = (op >> 1) & 7u;
            uint8_t ea = fetch8(m);
            uint8_t rel = fetch8(m);
            uint8_t val = rd8(m, ea);
            int is_set = (val >> bit) & 1u;
            if ((op & 1u) == 0u) {
                /* BRSET: C = bit, branch if set */
                m->cc &= (uint8_t)~M68705_CC_C;
                if (is_set) {
                    m->cc |= M68705_CC_C;
                    m->pc = (uint16_t)((m->pc + (int16_t)(int8_t)rel) & M68705_ADDR_MASK);
                }
            } else {
                /* BRCLR: C = bit, branch if clear */
                m->cc |= M68705_CC_C;
                if (!is_set) {
                    m->cc &= (uint8_t)~M68705_CC_C;
                    m->pc = (uint16_t)((m->pc + (int16_t)(int8_t)rel) & M68705_ADDR_MASK);
                }
            }
            break;
        }
        case 0x1u: { /* BSET / BCLR direct */
            unsigned bit = (op >> 1) & 7u;
            uint8_t ea = fetch8(m);
            uint8_t val = rd8(m, ea);
            uint8_t bit_mask = (uint8_t)(1u << bit);
            if ((op & 1u) == 0u) {
                wr8(m, ea, (uint8_t)(val | bit_mask));
            } else {
                wr8(m, ea, (uint8_t)(val & (uint8_t)~bit_mask));
            }
            break;
        }
        case 0x2u: { /* Branches */
            uint8_t rel = fetch8(m);
            int cond = 0;
            switch ((op >> 1) & 7u) {
                case 0u: cond = 1; break;                                               /* BRA/BRN */
                case 1u: cond = !(m->cc & (M68705_CC_C | M68705_CC_Z)); break;          /* BHI/BLS */
                case 2u: cond = !(m->cc & M68705_CC_C); break;                          /* BCC/BCS */
                case 3u: cond = !(m->cc & M68705_CC_Z); break;                          /* BNE/BEQ */
                case 4u: cond = !(m->cc & M68705_CC_H); break;                          /* BHCC/BHCS */
                case 5u: cond = !(m->cc & M68705_CC_N); break;                          /* BPL/BMI */
                case 6u: cond = !(m->cc & M68705_CC_I); break;                          /* BMC/BMS */
                case 7u: cond = (m->irq_line != 0u); break;                             /* BIL/BIH */
            }
            if ((op & 1u) != 0u) {
                cond = !cond;
            }
            if (cond) {
                m->pc = (uint16_t)((m->pc + (int16_t)(int8_t)rel) & M68705_ADDR_MASK);
            }
            break;
        }
        case 0x3u: /* RMW direct */
        case 0x6u: /* RMW indexed 1-byte offset */
        case 0x7u: /* RMW indexed no offset */
        {
            uint8_t lo = op & 0x0Fu;
            if (lo == 0x1u || lo == 0x2u || lo == 0x5u || lo == 0xBu || lo == 0xEu) {
                break; /* Illegal opcode */
            }
            uint16_t ea;
            if ((op >> 4) == 0x3u) {
                ea = fetch8(m);
            } else if ((op >> 4) == 0x6u) {
                ea = (uint16_t)((fetch8(m) + m->x) & M68705_ADDR_MASK);
            } else {
                ea = (uint16_t)(m->x & M68705_ADDR_MASK);
            }
            if (lo == 0xFu) {
                /* CLR writes 0 without reading */
                (void)do_rmw_op(m, lo, 0u);
                wr8(m, ea, 0u);
            } else {
                uint8_t val = rd8(m, ea);
                uint8_t res = do_rmw_op(m, lo, val);
                if (lo != 0xDu) { /* TST does not write back */
                    wr8(m, ea, res);
                }
            }
            break;
        }
        case 0x4u: { /* RMW A */
            uint8_t lo = op & 0x0Fu;
            if (lo != 0x1u && lo != 0x2u && lo != 0x5u && lo != 0xBu && lo != 0xEu) {
                m->a = do_rmw_op(m, lo, m->a);
            }
            break;
        }
        case 0x5u: { /* RMW X */
            uint8_t lo = op & 0x0Fu;
            if (lo != 0x1u && lo != 0x2u && lo != 0x5u && lo != 0xBu && lo != 0xEu) {
                m->x = do_rmw_op(m, lo, m->x);
            }
            break;
        }
        case 0x8u:
            switch (op) {
                case 0x80u: /* RTI */
                    m->cc = pull8(m);
                    m->a  = pull8(m);
                    m->x  = pull8(m);
                    m->pc = pull16(m);
                    break;
                case 0x81u: /* RTS */
                    m->pc = pull16(m);
                    break;
                case 0x83u: /* SWI */
                    push16(m, m->pc);
                    push8(m, m->x);
                    push8(m, m->a);
                    push8(m, m->cc);
                    m->cc |= M68705_CC_I;
                    m->pc = (uint16_t)(rd16(m, M68705_VEC_SWI) & M68705_ADDR_MASK);
                    break;
                default:
                    break;
            }
            break;
        case 0x9u:
            switch (op) {
                case 0x97u: m->x = m->a; break;                                /* TAX */
                case 0x98u: m->cc &= (uint8_t)~M68705_CC_C; break;             /* CLC */
                case 0x99u: m->cc |= M68705_CC_C; break;                       /* SEC */
                case 0x9Au: m->cc &= (uint8_t)~M68705_CC_I; break;             /* CLI */
                case 0x9Bu: m->cc |= M68705_CC_I; break;                       /* SEI */
                case 0x9Cu: m->sp = M68705_SP_MASK; break;                     /* RSP */
                case 0x9Du: break;                                             /* NOP */
                case 0x9Fu: m->a = m->x; break;                                /* TXA */
                default:    break;
            }
            break;
        default: { /* 0xA0..0xFF: IM, DI, EX, IX2, IX1, IX */
            uint8_t hi = op >> 4;
            uint8_t lo = op & 0x0Fu;

            if (op == 0xADu) { /* BSR */
                uint8_t rel = fetch8(m);
                push16(m, m->pc);
                m->pc = (uint16_t)((m->pc + (int16_t)(int8_t)rel) & M68705_ADDR_MASK);
                break;
            }
            if (hi == 0xAu && (lo == 0x7u || lo == 0xCu || lo == 0xFu)) {
                break; /* Illegal in immediate mode */
            }

            uint16_t ea = 0u;
            uint8_t val = 0u;
            int need_ea_only = (lo == 0x7u || lo == 0xCu || lo == 0xDu || lo == 0xFu);

            switch (hi) {
                case 0xAu: val = fetch8(m); break;
                case 0xBu: ea = fetch8(m); break;
                case 0xCu: ea = fetch16(m); break;
                case 0xDu: ea = (uint16_t)(fetch16(m) + m->x); break;
                case 0xEu: ea = (uint16_t)(fetch8(m) + m->x); break;
                case 0xFu: ea = m->x; break;
            }
            ea &= M68705_ADDR_MASK;
            if (hi != 0xAu && !need_ea_only) {
                val = rd8(m, ea);
            }

            switch (lo) {
                case 0x0u: { /* SUBA */
                    uint16_t r = (uint16_t)((uint16_t)m->a - (uint16_t)val);
                    set_nzc8(m, r);
                    m->a = (uint8_t)r;
                    break;
                }
                case 0x1u: { /* CMPA */
                    uint16_t r = (uint16_t)((uint16_t)m->a - (uint16_t)val);
                    set_nzc8(m, r);
                    break;
                }
                case 0x2u: { /* SBCA */
                    uint16_t r = (uint16_t)((uint16_t)m->a - (uint16_t)val - (m->cc & M68705_CC_C));
                    set_nzc8(m, r);
                    m->a = (uint8_t)r;
                    break;
                }
                case 0x3u: { /* CPX */
                    uint16_t r = (uint16_t)((uint16_t)m->x - (uint16_t)val);
                    set_nzc8(m, r);
                    break;
                }
                case 0x4u: /* ANDA */
                    m->a &= val;
                    set_nz8(m, m->a);
                    break;
                case 0x5u: /* BITA */
                    set_nz8(m, (uint8_t)(m->a & val));
                    break;
                case 0x6u: /* LDA */
                    m->a = val;
                    set_nz8(m, m->a);
                    break;
                case 0x7u: /* STA */
                    set_nz8(m, m->a);
                    wr8(m, ea, m->a);
                    break;
                case 0x8u: /* EORA */
                    m->a ^= val;
                    set_nz8(m, m->a);
                    break;
                case 0x9u: { /* ADCA */
                    uint16_t r = (uint16_t)((uint16_t)m->a + (uint16_t)val + (m->cc & M68705_CC_C));
                    set_hnzc8(m, m->a, val, r);
                    m->a = (uint8_t)r;
                    break;
                }
                case 0xAu: /* ORA */
                    m->a |= val;
                    set_nz8(m, m->a);
                    break;
                case 0xBu: { /* ADDA */
                    uint16_t r = (uint16_t)((uint16_t)m->a + (uint16_t)val);
                    set_hnzc8(m, m->a, val, r);
                    m->a = (uint8_t)r;
                    break;
                }
                case 0xCu: /* JMP */
                    m->pc = ea;
                    break;
                case 0xDu: /* JSR */
                    push16(m, m->pc);
                    m->pc = ea;
                    break;
                case 0xEu: /* LDX */
                    m->x = val;
                    set_nz8(m, m->x);
                    break;
                case 0xFu: /* STX */
                    set_nz8(m, m->x);
                    wr8(m, ea, m->x);
                    break;
            }
            break;
        }
    }

    m->cycles += cyc;
    timer_update(m, cyc);
    return (int)cyc;
}

void m68705_run(M68705 *m, uint64_t target_cycles) {
    while (m->cycles < target_cycles) {
        (void)m68705_step(m);
    }
}

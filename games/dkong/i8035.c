#include "i8035.h"

#include <string.h>

#define TIMER_ENABLED   0x01u
#define COUNTER_ENABLED 0x02u

#define C_FLAG 0x80u
#define A_FLAG 0x40u
#define F_FLAG 0x20u
#define B_FLAG 0x10u

static inline uint8_t *reg_ptr(I8035State *s, int idx) {
    return &s->ram[((s->psw & B_FLAG) ? 24 : 0) + (idx & 7)];
}

static inline uint8_t ram_r(const I8035State *s, uint8_t addr) {
    return s->ram[addr & 0x3Fu];
}

static inline void ram_w(I8035State *s, uint8_t addr, uint8_t val) {
    s->ram[addr & 0x3Fu] = val;
}

static inline uint8_t prog_r(const I8035 *m, uint16_t addr) {
    return m->rom[addr & 0x0FFFu];
}

static inline uint8_t fetch_byte(I8035 *m) {
    uint16_t addr = m->st.pc;
    m->st.pc = (uint16_t)(((addr + 1u) & 0x07FFu) | (addr & 0x0800u));
    return prog_r(m, addr);
}

/* dkong_a.cpp:1336-1339:
 *   virtual_p2 xorvalue = 0x20, read_cb<5> = dev_6h.bit3_r()
 */
static inline uint8_t vp2_read(const I8035State *s) {
    uint8_t res = s->vp2;
    uint8_t b3 = (uint8_t)((s->dev_6h >> 3) & 1u);
    res = (uint8_t)((res & ~0x20u) | (b3 << 5));
    return (uint8_t)(res ^ 0x20u);
}

/* dkong_a.cpp:1230-1243 */
static inline uint8_t tune_read(const I8035 *m, uint8_t offset) {
    uint8_t page = vp2_read(&m->st) & 0x47u;
    if (page & 0x40u) {
        /* ls175_3d: maskout=0xF0, xorvalue=0x0F */
        return (uint8_t)((~m->st.ls175_3d) & 0x0Fu);
    }
    uint16_t idx = (uint16_t)(0x1000u + ((uint16_t)(page & 7u) << 8) + offset);
    if (idx < sizeof(m->rom)) {
        return m->rom[idx];
    }
    return 0xFFu;
}

static inline uint8_t test_r(const I8035State *s, int which) {
    if (which == 0) {
        /* T0 = dev_6h.bit5_q_r() */
        return (uint8_t)(((~s->dev_6h) >> 5) & 1u);
    }
    /* T1 = dev_6h.bit4_q_r() */
    return (uint8_t)(((~s->dev_6h) >> 4) & 1u);
}

static inline void port_w(I8035State *s, int port, uint8_t val) {
    if (port == 1) {
        s->dac = val;
        s->dac_writes++;
    } else if (port == 2) {
        s->vp2 = val;
    }
}

static inline uint8_t port_r(const I8035State *s, int port) {
    if (port == 1) {
        return 0xFFu;
    }
    return vp2_read(s);
}

static inline void push_pc_psw(I8035State *s) {
    uint8_t sp = s->psw & 0x07u;
    ram_w(s, (uint8_t)(8u + 2u * sp), (uint8_t)(s->pc & 0xFFu));
    ram_w(s, (uint8_t)(9u + 2u * sp), (uint8_t)(((s->pc >> 8) & 0x0Fu) | (s->psw & 0xF0u)));
    s->psw = (uint8_t)((s->psw & 0xF0u) | ((sp + 1u) & 0x07u));
}

static inline void pull_pc_psw(I8035State *s) {
    uint8_t sp = (uint8_t)((s->psw - 1u) & 0x07u);
    uint16_t pc = (uint16_t)ram_r(s, (uint8_t)(8u + 2u * sp));
    pc |= (uint16_t)((uint16_t)ram_r(s, (uint8_t)(9u + 2u * sp)) << 8);
    s->psw = (uint8_t)(((pc >> 8) & 0xF0u) | sp);
    s->pc = (uint16_t)(pc & (s->irq_in_progress ? 0x07FFu : 0x0FFFu));
}

static inline void pull_pc(I8035State *s) {
    uint8_t sp = (uint8_t)((s->psw - 1u) & 0x07u);
    uint16_t pc = (uint16_t)ram_r(s, (uint8_t)(8u + 2u * sp));
    pc |= (uint16_t)((uint16_t)ram_r(s, (uint8_t)(9u + 2u * sp)) << 8);
    s->pc = (uint16_t)(pc & (s->irq_in_progress ? 0x07FFu : 0x0FFFu));
    s->psw = (uint8_t)((s->psw & 0xF0u) | sp);
}

static inline void exec_add(I8035State *s, uint8_t dat) {
    uint16_t tmp = (uint16_t)s->a + (uint16_t)dat;
    uint16_t tmp4 = (uint16_t)(s->a & 0x0Fu) + (uint16_t)(dat & 0x0Fu);
    s->psw &= (uint8_t)(~(C_FLAG | A_FLAG));
    s->psw |= (uint8_t)((tmp4 << 2) & A_FLAG);
    s->psw |= (uint8_t)((tmp >> 1) & C_FLAG);
    s->a = (uint8_t)tmp;
}

static inline void exec_addc(I8035State *s, uint8_t dat) {
    uint8_t cin = (uint8_t)((s->psw & C_FLAG) >> 7);
    uint16_t tmp = (uint16_t)s->a + (uint16_t)dat + (uint16_t)cin;
    uint16_t tmp4 = (uint16_t)(s->a & 0x0Fu) + (uint16_t)(dat & 0x0Fu) + (uint16_t)cin;
    s->psw &= (uint8_t)(~(C_FLAG | A_FLAG));
    s->psw |= (uint8_t)((tmp4 << 2) & A_FLAG);
    s->psw |= (uint8_t)((tmp >> 1) & C_FLAG);
    s->a = (uint8_t)tmp;
}

static inline void exec_jmp(I8035State *s, uint16_t addr) {
    uint16_t a11 = s->irq_in_progress ? 0u : s->a11;
    s->pc = (uint16_t)(addr | a11);
}

static inline void exec_call(I8035State *s, uint16_t addr) {
    push_pc_psw(s);
    exec_jmp(s, addr);
}

static inline void exec_jcc(I8035 *m, int cond) {
    uint16_t pch = (uint16_t)(m->st.pc & 0x0F00u);
    uint8_t off = fetch_byte(m);
    if (cond) {
        m->st.pc = (uint16_t)(pch | off);
    }
}

static int burn_cycles(I8035State *s, int count) {
    if (s->timecount_enabled) {
        int timerover = 0;

        if (s->timecount_enabled & TIMER_ENABLED) {
            uint8_t oldt = s->timer;
            s->prescaler = (uint8_t)(s->prescaler + count);
            s->timer = (uint8_t)(s->timer + (s->prescaler >> 5));
            s->prescaler &= 0x1Fu;
            if (s->timer < oldt) {
                timerover = 1;
            }
        } else if (s->timecount_enabled & COUNTER_ENABLED) {
            for (int i = 0; i < count; i++) {
                s->t1_history = (uint8_t)((s->t1_history << 1) | (test_r(s, 1) & 1u));
                if ((s->t1_history & 3u) == 2u) {
                    s->timer = (uint8_t)(s->timer + 1u);
                    if (s->timer == 0u) {
                        timerover = 1;
                    }
                }
            }
        }

        if (timerover) {
            s->timer_flag = 1u;
            if (s->tirq_enabled) {
                s->timer_overflow = 1u;
            }
        }
    }

    s->cycles += (uint64_t)count;
    return count;
}

static int check_irqs(I8035 *m) {
    I8035State *s = &m->st;
    if (s->irq_in_progress) {
        return 0;
    }

    if (s->irq_state && s->xirq_enabled) {
        int cyc = burn_cycles(s, 2);
        s->irq_in_progress = 1u;
        s->irq_count++;

        if (s->irq_polled) {
            s->pc = (uint16_t)(((s->prev_pc + 1u) & 0x07FFu) | (s->prev_pc & 0x0800u));
            exec_jcc(m, 1);
        }

        exec_call(s, 0x0003u);
        return cyc;
    }

    if (s->timer_overflow && s->tirq_enabled) {
        int cyc = burn_cycles(s, 2);
        s->irq_in_progress = 1u;
        s->irq_count++;
        exec_call(s, 0x0007u);
        s->timer_overflow = 0u;
        return cyc;
    }

    return 0;
}

void i8035_reset(I8035 *m) {
    memset(&m->st, 0, sizeof(m->st));
    m->st.p1 = 0xFFu;
    m->st.p2 = 0xFFu;
    m->st.vp2 = 0xFFu;
    m->st.dac = 0xFFu;
}

void i8035_set_cmd(I8035 *m, uint8_t val) {
    m->st.ls175_3d = val;
}

void i8035_set_6h_bit(I8035 *m, uint8_t bit, uint8_t val) {
    uint8_t mask = (uint8_t)(1u << (bit & 7u));
    if (val & 1u) {
        m->st.dev_6h |= mask;
    } else {
        m->st.dev_6h &= (uint8_t)(~mask);
    }
}

void i8035_set_irq(I8035 *m, int state) {
    m->st.irq_state = (state != 0) ? 1u : 0u;
}

uint8_t i8035_get_in2_bit6(const I8035 *m) {
    /* IN2 bit 6 = virtual_p2.bit4_q_r() */
    return ((m->st.vp2 & 0x10u) == 0u) ? 0x40u : 0x00u;
}

int i8035_step(I8035 *m) {
    I8035State *s = &m->st;
    int cyc = check_irqs(m);
    s->irq_polled = 0u;

    s->prev_pc = s->pc;
    uint8_t op = fetch_byte(m);

    /* Fast dispatch for register-indexed families */
    if ((op & 0xF8u) == 0x18u) { /* INC Rn */
        (*reg_ptr(s, op & 7))++;
        return cyc + burn_cycles(s, 1);
    }
    if ((op & 0xF8u) == 0x28u) { /* XCH A,Rn */
        uint8_t *r = reg_ptr(s, op & 7);
        uint8_t t = s->a; s->a = *r; *r = t;
        return cyc + burn_cycles(s, 1);
    }
    if ((op & 0xF8u) == 0x48u) { /* ORL A,Rn */
        s->a |= *reg_ptr(s, op & 7);
        return cyc + burn_cycles(s, 1);
    }
    if ((op & 0xF8u) == 0x58u) { /* ANL A,Rn */
        s->a &= *reg_ptr(s, op & 7);
        return cyc + burn_cycles(s, 1);
    }
    if ((op & 0xF8u) == 0x68u) { /* ADD A,Rn */
        exec_add(s, *reg_ptr(s, op & 7));
        return cyc + burn_cycles(s, 1);
    }
    if ((op & 0xF8u) == 0x78u) { /* ADDC A,Rn */
        exec_addc(s, *reg_ptr(s, op & 7));
        return cyc + burn_cycles(s, 1);
    }
    if ((op & 0xF8u) == 0xA8u) { /* MOV Rn,A */
        *reg_ptr(s, op & 7) = s->a;
        return cyc + burn_cycles(s, 1);
    }
    if ((op & 0xF8u) == 0xB8u) { /* MOV Rn,#imm */
        *reg_ptr(s, op & 7) = fetch_byte(m);
        return cyc + burn_cycles(s, 2);
    }
    if ((op & 0xF8u) == 0xC8u) { /* DEC Rn */
        (*reg_ptr(s, op & 7))--;
        return cyc + burn_cycles(s, 1);
    }
    if ((op & 0xF8u) == 0xD8u) { /* XRL A,Rn */
        s->a ^= *reg_ptr(s, op & 7);
        return cyc + burn_cycles(s, 1);
    }
    if ((op & 0xF8u) == 0xE8u) { /* DJNZ Rn,addr */
        uint8_t *r = reg_ptr(s, op & 7);
        *r = (uint8_t)(*r - 1u);
        exec_jcc(m, *r != 0u);
        return cyc + burn_cycles(s, 2);
    }
    if ((op & 0xF8u) == 0xF8u) { /* MOV A,Rn */
        s->a = *reg_ptr(s, op & 7);
        return cyc + burn_cycles(s, 1);
    }

    switch (op) {
        case 0x00: return cyc + burn_cycles(s, 1); /* NOP */
        case 0x02: return cyc + burn_cycles(s, 2); /* OUTL BUS,A (unused in dkong) */
        case 0x03: exec_add(s, fetch_byte(m)); return cyc + burn_cycles(s, 2); /* ADD A,#n */
        case 0x04: exec_jmp(s, fetch_byte(m) | 0x000u); return cyc + burn_cycles(s, 2);
        case 0x05: s->xirq_enabled = 1u; return cyc + burn_cycles(s, 1); /* EN I */
        case 0x07: s->a = (uint8_t)(s->a - 1u); return cyc + burn_cycles(s, 1); /* DEC A */
        case 0x08: s->a = tune_read(m, 0u); return cyc + burn_cycles(s, 2); /* INS A,BUS */
        case 0x09: s->a = (uint8_t)(port_r(s, 1) & s->p1); return cyc + burn_cycles(s, 2); /* IN A,P1 */
        case 0x0A: s->a = (uint8_t)(port_r(s, 2) & s->p2); return cyc + burn_cycles(s, 2); /* IN A,P2 */

        case 0x10: { uint8_t a = *reg_ptr(s, 0); ram_w(s, a, (uint8_t)(ram_r(s, a) + 1u)); return cyc + burn_cycles(s, 1); }
        case 0x11: { uint8_t a = *reg_ptr(s, 1); ram_w(s, a, (uint8_t)(ram_r(s, a) + 1u)); return cyc + burn_cycles(s, 1); }
        case 0x12: exec_jcc(m, (s->a & 0x01u) != 0u); return cyc + burn_cycles(s, 2);
        case 0x13: exec_addc(s, fetch_byte(m)); return cyc + burn_cycles(s, 2); /* ADDC A,#n */
        case 0x14: exec_call(s, fetch_byte(m) | 0x000u); return cyc + burn_cycles(s, 2);
        case 0x15: s->xirq_enabled = 0u; return cyc + burn_cycles(s, 1); /* DIS I */
        case 0x16: exec_jcc(m, s->timer_flag != 0u); s->timer_flag = 0u; return cyc + burn_cycles(s, 2); /* JTF */
        case 0x17: s->a = (uint8_t)(s->a + 1u); return cyc + burn_cycles(s, 1); /* INC A */

        case 0x20: { uint8_t a = *reg_ptr(s, 0); uint8_t t = s->a; s->a = ram_r(s, a); ram_w(s, a, t); return cyc + burn_cycles(s, 1); }
        case 0x21: { uint8_t a = *reg_ptr(s, 1); uint8_t t = s->a; s->a = ram_r(s, a); ram_w(s, a, t); return cyc + burn_cycles(s, 1); }
        case 0x23: s->a = fetch_byte(m); return cyc + burn_cycles(s, 2); /* MOV A,#n */
        case 0x24: exec_jmp(s, fetch_byte(m) | 0x100u); return cyc + burn_cycles(s, 2);
        case 0x25: s->tirq_enabled = 1u; return cyc + burn_cycles(s, 1); /* EN TCNTI */
        case 0x26: exec_jcc(m, test_r(s, 0) == 0u); return cyc + burn_cycles(s, 2); /* JNT0 */
        case 0x27: s->a = 0u; return cyc + burn_cycles(s, 1); /* CLR A */

        case 0x30: { uint8_t a = *reg_ptr(s, 0); uint8_t r = ram_r(s, a); ram_w(s, a, (uint8_t)((r & 0xF0u) | (s->a & 0x0Fu))); s->a = (uint8_t)((s->a & 0xF0u) | (r & 0x0Fu)); return cyc + burn_cycles(s, 1); }
        case 0x31: { uint8_t a = *reg_ptr(s, 1); uint8_t r = ram_r(s, a); ram_w(s, a, (uint8_t)((r & 0xF0u) | (s->a & 0x0Fu))); s->a = (uint8_t)((s->a & 0xF0u) | (r & 0x0Fu)); return cyc + burn_cycles(s, 1); }
        case 0x32: exec_jcc(m, (s->a & 0x02u) != 0u); return cyc + burn_cycles(s, 2);
        case 0x34: exec_call(s, fetch_byte(m) | 0x100u); return cyc + burn_cycles(s, 2);
        case 0x35: s->tirq_enabled = 0u; s->timer_overflow = 0u; return cyc + burn_cycles(s, 1); /* DIS TCNTI */
        case 0x36: exec_jcc(m, test_r(s, 0) != 0u); return cyc + burn_cycles(s, 2); /* JT0 */
        case 0x37: s->a ^= 0xFFu; return cyc + burn_cycles(s, 1); /* CPL A */
        case 0x39: s->p1 = s->a; port_w(s, 1, s->p1); return cyc + burn_cycles(s, 2); /* OUTL P1,A */
        case 0x3A: s->p2 = s->a; port_w(s, 2, s->p2); return cyc + burn_cycles(s, 2); /* OUTL P2,A */

        case 0x40: s->a |= ram_r(s, *reg_ptr(s, 0)); return cyc + burn_cycles(s, 1);
        case 0x41: s->a |= ram_r(s, *reg_ptr(s, 1)); return cyc + burn_cycles(s, 1);
        case 0x42: s->a = s->timer; return cyc + burn_cycles(s, 1); /* MOV A,T */
        case 0x43: s->a |= fetch_byte(m); return cyc + burn_cycles(s, 2); /* ORL A,#n */
        case 0x44: exec_jmp(s, fetch_byte(m) | 0x200u); return cyc + burn_cycles(s, 2);
        case 0x45: /* STRT CNT */
            if (!(s->timecount_enabled & COUNTER_ENABLED)) {
                s->t1_history = test_r(s, 1);
            }
            s->timecount_enabled = COUNTER_ENABLED;
            return cyc + burn_cycles(s, 1);
        case 0x46: exec_jcc(m, test_r(s, 1) == 0u); return cyc + burn_cycles(s, 2); /* JNT1 */
        case 0x47: s->a = (uint8_t)((s->a << 4) | (s->a >> 4)); return cyc + burn_cycles(s, 1); /* SWAP A */

        case 0x50: s->a &= ram_r(s, *reg_ptr(s, 0)); return cyc + burn_cycles(s, 1);
        case 0x51: s->a &= ram_r(s, *reg_ptr(s, 1)); return cyc + burn_cycles(s, 1);
        case 0x52: exec_jcc(m, (s->a & 0x04u) != 0u); return cyc + burn_cycles(s, 2);
        case 0x53: s->a &= fetch_byte(m); return cyc + burn_cycles(s, 2); /* ANL A,#n */
        case 0x54: exec_call(s, fetch_byte(m) | 0x200u); return cyc + burn_cycles(s, 2);
        case 0x55: s->timecount_enabled = TIMER_ENABLED; s->prescaler = 0u; return cyc + burn_cycles(s, 1); /* STRT T */
        case 0x56: exec_jcc(m, test_r(s, 1) != 0u); return cyc + burn_cycles(s, 2); /* JT1 */
        case 0x57: /* DA A */
            if ((s->a & 0x0Fu) > 0x09u || (s->psw & A_FLAG)) {
                if (s->a > 0xF9u) s->psw |= C_FLAG;
                s->a = (uint8_t)(s->a + 0x06u);
            }
            if ((s->a & 0xF0u) > 0x90u || (s->psw & C_FLAG)) {
                s->a = (uint8_t)(s->a + 0x60u);
                s->psw |= C_FLAG;
            }
            return cyc + burn_cycles(s, 1);

        case 0x60: exec_add(s, ram_r(s, *reg_ptr(s, 0))); return cyc + burn_cycles(s, 1);
        case 0x61: exec_add(s, ram_r(s, *reg_ptr(s, 1))); return cyc + burn_cycles(s, 1);
        case 0x62: s->timer = s->a; return cyc + burn_cycles(s, 1); /* MOV T,A */
        case 0x64: exec_jmp(s, fetch_byte(m) | 0x300u); return cyc + burn_cycles(s, 2);
        case 0x65: s->timecount_enabled = 0u; return cyc + burn_cycles(s, 1); /* STOP TCNT */
        case 0x67: { /* RRC A */
            uint8_t newc = (uint8_t)((s->a << 7) & C_FLAG);
            s->a = (uint8_t)((s->a >> 1) | (s->psw & C_FLAG));
            s->psw = (uint8_t)((s->psw & ~C_FLAG) | newc);
            return cyc + burn_cycles(s, 1);
        }

        case 0x70: exec_addc(s, ram_r(s, *reg_ptr(s, 0))); return cyc + burn_cycles(s, 1);
        case 0x71: exec_addc(s, ram_r(s, *reg_ptr(s, 1))); return cyc + burn_cycles(s, 1);
        case 0x72: exec_jcc(m, (s->a & 0x08u) != 0u); return cyc + burn_cycles(s, 2);
        case 0x74: exec_call(s, fetch_byte(m) | 0x300u); return cyc + burn_cycles(s, 2);
        case 0x75: return cyc + burn_cycles(s, 1); /* ENT0 CLK (ignored) */
        case 0x76: exec_jcc(m, s->f1 != 0u); return cyc + burn_cycles(s, 2); /* JF1 */
        case 0x77: s->a = (uint8_t)((s->a >> 1) | (s->a << 7)); return cyc + burn_cycles(s, 1); /* RR A */

        case 0x80: s->a = tune_read(m, *reg_ptr(s, 0)); return cyc + burn_cycles(s, 2); /* MOVX A,@R0 */
        case 0x81: s->a = tune_read(m, *reg_ptr(s, 1)); return cyc + burn_cycles(s, 2); /* MOVX A,@R1 */
        case 0x83: pull_pc(s); return cyc + burn_cycles(s, 2); /* RET */
        case 0x84: exec_jmp(s, fetch_byte(m) | 0x400u); return cyc + burn_cycles(s, 2);
        case 0x85: s->psw &= (uint8_t)(~F_FLAG); return cyc + burn_cycles(s, 1); /* CLR F0 */
        case 0x86: s->irq_polled = (s->irq_state == 0u) ? 1u : 0u; exec_jcc(m, s->irq_state != 0u); return cyc + burn_cycles(s, 2); /* JNI */
        case 0x88: (void)fetch_byte(m); return cyc + burn_cycles(s, 2); /* ORL BUS,#n */
        case 0x89: s->p1 |= fetch_byte(m); port_w(s, 1, s->p1); return cyc + burn_cycles(s, 2); /* ORL P1,#n */
        case 0x8A: s->p2 |= fetch_byte(m); port_w(s, 2, s->p2); return cyc + burn_cycles(s, 2); /* ORL P2,#n */

        case 0x90: return cyc + burn_cycles(s, 2); /* MOVX @R0,A (unused) */
        case 0x91: return cyc + burn_cycles(s, 2); /* MOVX @R1,A (unused) */
        case 0x92: exec_jcc(m, (s->a & 0x10u) != 0u); return cyc + burn_cycles(s, 2);
        case 0x93: s->irq_in_progress = 0u; pull_pc_psw(s); return cyc + burn_cycles(s, 2); /* RETR */
        case 0x94: exec_call(s, fetch_byte(m) | 0x400u); return cyc + burn_cycles(s, 2);
        case 0x95: s->psw ^= F_FLAG; return cyc + burn_cycles(s, 1); /* CPL F0 */
        case 0x96: exec_jcc(m, s->a != 0u); return cyc + burn_cycles(s, 2); /* JNZ */
        case 0x97: s->psw &= (uint8_t)(~C_FLAG); return cyc + burn_cycles(s, 1); /* CLR C */
        case 0x98: (void)fetch_byte(m); return cyc + burn_cycles(s, 2); /* ANL BUS,#n */
        case 0x99: s->p1 &= fetch_byte(m); port_w(s, 1, s->p1); return cyc + burn_cycles(s, 2); /* ANL P1,#n */
        case 0x9A: s->p2 &= fetch_byte(m); port_w(s, 2, s->p2); return cyc + burn_cycles(s, 2); /* ANL P2,#n */

        case 0xA0: ram_w(s, *reg_ptr(s, 0), s->a); return cyc + burn_cycles(s, 1);
        case 0xA1: ram_w(s, *reg_ptr(s, 1), s->a); return cyc + burn_cycles(s, 1);
        case 0xA3: s->a = prog_r(m, (uint16_t)((s->pc & 0x0F00u) | s->a)); return cyc + burn_cycles(s, 2); /* MOVP A,@A */
        case 0xA4: exec_jmp(s, fetch_byte(m) | 0x500u); return cyc + burn_cycles(s, 2);
        case 0xA5: s->f1 = 0u; return cyc + burn_cycles(s, 1); /* CLR F1 */
        case 0xA7: s->psw ^= C_FLAG; return cyc + burn_cycles(s, 1); /* CPL C */

        case 0xB0: ram_w(s, *reg_ptr(s, 0), fetch_byte(m)); return cyc + burn_cycles(s, 2);
        case 0xB1: ram_w(s, *reg_ptr(s, 1), fetch_byte(m)); return cyc + burn_cycles(s, 2);
        case 0xB2: exec_jcc(m, (s->a & 0x20u) != 0u); return cyc + burn_cycles(s, 2);
        case 0xB3: s->pc = (uint16_t)((s->pc & 0x0F00u) | prog_r(m, (uint16_t)((s->pc & 0x0F00u) | s->a))); return cyc + burn_cycles(s, 2); /* JMPP @A */
        case 0xB4: exec_call(s, fetch_byte(m) | 0x500u); return cyc + burn_cycles(s, 2);
        case 0xB5: s->f1 ^= 1u; return cyc + burn_cycles(s, 1); /* CPL F1 */
        case 0xB6: exec_jcc(m, (s->psw & F_FLAG) != 0u); return cyc + burn_cycles(s, 2); /* JF0 */

        case 0xC4: exec_jmp(s, fetch_byte(m) | 0x600u); return cyc + burn_cycles(s, 2);
        case 0xC5: s->psw &= (uint8_t)(~B_FLAG); return cyc + burn_cycles(s, 1); /* SEL RB0 */
        case 0xC6: exec_jcc(m, s->a == 0u); return cyc + burn_cycles(s, 2); /* JZ */
        case 0xC7: s->a = (uint8_t)(s->psw | 0x08u); return cyc + burn_cycles(s, 1); /* MOV A,PSW */

        case 0xD0: s->a ^= ram_r(s, *reg_ptr(s, 0)); return cyc + burn_cycles(s, 1);
        case 0xD1: s->a ^= ram_r(s, *reg_ptr(s, 1)); return cyc + burn_cycles(s, 1);
        case 0xD2: exec_jcc(m, (s->a & 0x40u) != 0u); return cyc + burn_cycles(s, 2);
        case 0xD3: s->a ^= fetch_byte(m); return cyc + burn_cycles(s, 2); /* XRL A,#n */
        case 0xD4: exec_call(s, fetch_byte(m) | 0x600u); return cyc + burn_cycles(s, 2);
        case 0xD5: s->psw |= B_FLAG; return cyc + burn_cycles(s, 1); /* SEL RB1 */
        case 0xD7: s->psw = (uint8_t)(s->a & ~0x08u); return cyc + burn_cycles(s, 1); /* MOV PSW,A */

        case 0xE3: s->a = prog_r(m, (uint16_t)(0x0300u | s->a)); return cyc + burn_cycles(s, 2); /* MOVP3 A,@A */
        case 0xE4: exec_jmp(s, fetch_byte(m) | 0x700u); return cyc + burn_cycles(s, 2);
        case 0xE5: s->a11 = 0x000u; return cyc + burn_cycles(s, 1); /* SEL MB0 */
        case 0xE6: exec_jcc(m, (s->psw & C_FLAG) == 0u); return cyc + burn_cycles(s, 2); /* JNC */
        case 0xE7: s->a = (uint8_t)((s->a << 1) | (s->a >> 7)); return cyc + burn_cycles(s, 1); /* RL A */

        case 0xF0: s->a = ram_r(s, *reg_ptr(s, 0)); return cyc + burn_cycles(s, 1);
        case 0xF1: s->a = ram_r(s, *reg_ptr(s, 1)); return cyc + burn_cycles(s, 1);
        case 0xF2: exec_jcc(m, (s->a & 0x80u) != 0u); return cyc + burn_cycles(s, 2);
        case 0xF4: exec_call(s, fetch_byte(m) | 0x700u); return cyc + burn_cycles(s, 2);
        case 0xF5: s->a11 = 0x800u; return cyc + burn_cycles(s, 1); /* SEL MB1 */
        case 0xF6: exec_jcc(m, (s->psw & C_FLAG) != 0u); return cyc + burn_cycles(s, 2); /* JC */
        case 0xF7: { /* RLC A */
            uint8_t newc = (uint8_t)(s->a & C_FLAG);
            s->a = (uint8_t)((s->a << 1) | (s->psw >> 7));
            s->psw = (uint8_t)((s->psw & ~C_FLAG) | newc);
            return cyc + burn_cycles(s, 1);
        }

        default:
            /* Undocumented / unused opcode: treat as 1-cycle NOP */
            return cyc + burn_cycles(s, 1);
    }
}

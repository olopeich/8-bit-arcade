#include "m6803rt.h"

static void m6803_write_port2(M6803CPU *c) {
    if (!c->p2_written || !c->p2_out) {
        return;
    }
    uint8_t data = c->p2_data;
    uint8_t ddr  = (uint8_t)(c->p2_ddr & 0x1Fu);
    if (ddr != 0x1Fu && ddr != 0x00u) {
        data = (uint8_t)((c->p2_data & ddr) | (ddr ^ 0xFFu));
    }
    data &= 0x1Fu;
    c->p2_out(c->user, data);
}

static void m6803_write_port1(M6803CPU *c) {
    if (!c->p1_out) {
        return;
    }
    uint8_t data = (uint8_t)((c->p1_data & c->p1_ddr) | (c->p1_ddr ^ 0xFFu));
    c->p1_out(c->user, data);
}

void m6803_timer_sync(M6803CPU *c) {
    if (!c->timer_enabled) {
        return;
    }
    if (c->cycles <= c->timer_last_cyc) {
        c->timer_last_cyc = c->cycles;
        return;
    }
    uint64_t delta = c->cycles - c->timer_last_cyc;
    uint32_t old_cnt = c->timer_cnt;
    /* Check TOF (wrap past 0xFFFF -> 0x0000) */
    if ((uint64_t)old_cnt + delta >= 0x10000u) {
        c->tcsr |= M6803_TCSR_TOF;
        c->pending_tcsr |= M6803_TCSR_TOF;
    }
    /* Check OCF (match timer_ocr) */
    uint32_t dist = (uint32_t)((uint16_t)(c->timer_ocr - (uint16_t)old_cnt));
    if ((dist > 0u && (uint64_t)dist <= delta) || (dist == 0u && delta >= 0x10000u)) {
        c->tcsr |= M6803_TCSR_OCF;
        c->pending_tcsr |= M6803_TCSR_OCF;
    }
    c->timer_cnt = (uint16_t)(old_cnt + (uint32_t)(delta & 0xFFFFu));
    c->timer_last_cyc = c->cycles;
}

uint64_t m6803_next_timer_cycle(const M6803CPU *c) {
    if (!c->timer_enabled) {
        return UINT64_MAX;
    }
    uint64_t best = UINT64_MAX;
    if ((c->tcsr & M6803_TCSR_EOCI) && !(c->tcsr & M6803_TCSR_OCF)) {
        uint32_t dist = (uint32_t)((uint16_t)(c->timer_ocr - c->timer_cnt));
        if (dist == 0u) dist = 0x10000u;
        uint64_t ev = c->timer_last_cyc + dist;
        if (ev < best) best = ev;
    }
    if ((c->tcsr & M6803_TCSR_ETOI) && !(c->tcsr & M6803_TCSR_TOF)) {
        uint32_t dist = 0x10000u - (uint32_t)c->timer_cnt;
        uint64_t ev = c->timer_last_cyc + dist;
        if (ev < best) best = ev;
    }
    return best;
}

uint8_t m6803_r8(M6803CPU *c, uint16_t addr) {
    if (c->ext_io_mode) {
        if (c->ext_read) {
            return c->ext_read(c->user, addr);
        }
        return c->rom ? c->rom[addr] : 0xFFu;
    }
    if (addr < 0x0020u) {
        switch (addr) {
            case 0x0000u: return 0xFFu; /* P1 DDR write-only */
            case 0x0001u: return 0xFFu; /* P2 DDR write-only */
            case 0x0002u: {
                uint8_t ddr = c->p1_ddr;
                if (ddr == 0xFFu) return c->p1_data;
                uint8_t ext = c->p1_in ? c->p1_in(c->user) : 0xFFu;
                return (uint8_t)((ext & (uint8_t)~ddr) | (c->p1_data & ddr));
            }
            case 0x0003u: {
                uint8_t ddr = c->p2_ddr;
                if (ddr == 0xFFu) return c->p2_data;
                uint8_t ext = c->p2_in ? c->p2_in(c->user) : 0x00u;
                return (uint8_t)((ext & (uint8_t)~ddr) | (c->p2_data & ddr));
            }
            case 0x0004u:
            case 0x0005u:
                return 0xFFu;
            case 0x0008u:
                if (c->timer_enabled) {
                    m6803_timer_sync(c);
                    c->pending_tcsr = 0u;
                    return c->tcsr;
                }
                return 0x00u;
            case 0x0009u:
                if (c->timer_enabled) {
                    m6803_timer_sync(c);
                    if (!(c->pending_tcsr & M6803_TCSR_TOF)) {
                        c->tcsr &= (uint8_t)~M6803_TCSR_TOF;
                    }
                    return (uint8_t)(c->timer_cnt >> 8);
                }
                return 0x00u;
            case 0x000Au:
                if (c->timer_enabled) {
                    m6803_timer_sync(c);
                    return (uint8_t)(c->timer_cnt & 0xFFu);
                }
                return 0x00u;
            case 0x000Bu:
                return c->timer_enabled ? (uint8_t)(c->timer_ocr >> 8) : 0x00u;
            case 0x000Cu:
                return c->timer_enabled ? (uint8_t)(c->timer_ocr & 0xFFu) : 0x00u;
            default:
                return 0x00u;
        }
    }
    if (addr >= 0x0080u && addr <= 0x00FFu) {
        return c->ram[addr - 0x0080u];
    }
    if (c->ext_read) {
        return c->ext_read(c->user, addr);
    }
    if (c->rom) {
        return c->rom[addr];
    }
    return 0xFFu;
}

void m6803_w8(M6803CPU *c, uint16_t addr, uint8_t val) {
    if (c->ext_io_mode) {
        if (c->ext_write) {
            c->ext_write(c->user, addr, val);
        }
        return;
    }
    if (addr < 0x0020u) {
        switch (addr) {
            case 0x0000u:
                if (c->p1_ddr != val) {
                    c->p1_ddr = val;
                    m6803_write_port1(c);
                }
                return;
            case 0x0001u:
                if (c->p2_ddr != val) {
                    c->p2_ddr = val;
                    m6803_write_port2(c);
                }
                return;
            case 0x0002u:
                c->p1_data = val;
                m6803_write_port1(c);
                return;
            case 0x0003u:
                c->p2_data = val;
                c->p2_written = 1u;
                m6803_write_port2(c);
                return;
            case 0x0008u:
                if (c->timer_enabled) {
                    m6803_timer_sync(c);
                    c->tcsr = (uint8_t)((val & 0x1Fu) | (c->tcsr & 0xE0u));
                    c->pending_tcsr &= c->tcsr;
                }
                return;
            case 0x0009u:
                if (c->timer_enabled) {
                    m6803_timer_sync(c);
                    c->latch09 = val;
                    c->timer_cnt = 0xFFF8u;
                }
                return;
            case 0x000Au:
                if (c->timer_enabled) {
                    m6803_timer_sync(c);
                    c->timer_cnt = (uint16_t)(((uint16_t)c->latch09 << 8) | val);
                }
                return;
            case 0x000Bu:
                if (c->timer_enabled) {
                    m6803_timer_sync(c);
                    if (!(c->pending_tcsr & M6803_TCSR_OCF)) {
                        c->tcsr &= (uint8_t)~M6803_TCSR_OCF;
                    }
                    c->timer_ocr = (uint16_t)(((uint16_t)val << 8) | (c->timer_ocr & 0x00FFu));
                }
                return;
            case 0x000Cu:
                if (c->timer_enabled) {
                    m6803_timer_sync(c);
                    if (!(c->pending_tcsr & M6803_TCSR_OCF)) {
                        c->tcsr &= (uint8_t)~M6803_TCSR_OCF;
                    }
                    c->timer_ocr = (uint16_t)((c->timer_ocr & 0xFF00u) | val);
                }
                return;
            default:
                return;
        }
    }
    if (addr >= 0x0080u && addr <= 0x00FFu) {
        c->ram[addr - 0x0080u] = val;
        return;
    }
    if (c->ext_write) {
        c->ext_write(c->user, addr, val);
    }
}

uint16_t m6803_r16(M6803CPU *c, uint16_t addr) {
    uint16_t hi = (uint16_t)m6803_r8(c, addr);
    uint16_t lo = (uint16_t)m6803_r8(c, (uint16_t)(addr + 1u));
    return (uint16_t)((hi << 8) | lo);
}

void m6803_w16(M6803CPU *c, uint16_t addr, uint16_t val) {
    m6803_w8(c, addr, (uint8_t)(val >> 8));
    m6803_w8(c, (uint16_t)(addr + 1u), (uint8_t)(val & 0xFFu));
}

void m6803_push8(M6803CPU *c, uint8_t val) {
    m6803_w8(c, c->s, val);
    c->s = (uint16_t)(c->s - 1u);
}

uint8_t m6803_pull8(M6803CPU *c) {
    c->s = (uint16_t)(c->s + 1u);
    return m6803_r8(c, c->s);
}

void m6803_push16(M6803CPU *c, uint16_t val) {
    m6803_push8(c, (uint8_t)(val & 0xFFu));
    m6803_push8(c, (uint8_t)(val >> 8));
}

uint16_t m6803_pull16(M6803CPU *c) {
    uint16_t hi = (uint16_t)m6803_pull8(c);
    uint16_t lo = (uint16_t)m6803_pull8(c);
    return (uint16_t)((hi << 8) | lo);
}

void m6803_reset(M6803CPU *c) {
    c->a = 0u;
    c->b = 0u;
    c->x = 0u;
    c->s = 0u;
    c->cc = 0xD0u; /* 11010000: bits 7..6=1, I=1 */
    c->wai = 0u;
    c->slp = 0u;
    c->nmi_line = 0u;
    c->nmi_pending = 0u;
    c->irq_line = 0u;
    c->cli_delay = 0u;
    c->stop = 0u;
    c->tcsr = 0u;
    c->pending_tcsr = 0u;
    c->latch09 = 0u;
    c->timer_cnt = 0u;
    c->timer_ocr = 0xFFFFu;
    c->timer_last_cyc = 0u;
    c->missing_hit = 0u;
    c->missing_pc = 0u;
    c->missing_from = 0u;
    c->cycles = 0u;
    c->p1_ddr = 0u;
    c->p2_ddr = 0u;
    c->p1_data = 0u;
    c->p2_data = 0u;
    c->p2_written = 0u;
    for (int i = 0; i < 128; i++) {
        c->ram[i] = 0u;
    }
    c->pc = m6803_r16(c, 0xFFFEu);
}

void m6803_set_nmi(M6803CPU *c, int state) {
    uint8_t st = state ? 1u : 0u;
    if (!c->nmi_line && st) {
        c->nmi_pending = 1u;
    }
    c->nmi_line = st;
}

void m6803_set_irq(M6803CPU *c, int state) {
    c->irq_line = state ? 1u : 0u;
}

void m6803_enter_irq(M6803CPU *c, uint16_t vector) {
    if (c->slp) {
        c->slp = 0u;
    }
    if (c->wai) {
        c->wai = 0u;
        c->cycles += 4u;
    } else {
        m6803_push16(c, c->pc);
        m6803_push16(c, c->x);
        m6803_push8(c, c->a);
        m6803_push8(c, c->b);
        m6803_push8(c, c->cc);
        c->cycles += 12u;
    }
    c->cc |= M6803_CC_I;
    c->pc = m6803_r16(c, vector);
}

int m6803_check_irq(M6803CPU *c) {
    if (c->timer_enabled) {
        m6803_timer_sync(c);
    }
    if (c->nmi_pending) {
        c->nmi_pending = 0u;
        c->cli_delay = 0u;
        m6803_enter_irq(c, 0xFFFCu);
        return 1;
    }
    if (!(c->cc & M6803_CC_I)) {
        if (c->cli_delay) {
            return 0;
        }
        if (c->irq_line) {
            m6803_enter_irq(c, 0xFFF8u);
            return 1;
        }
        if (c->timer_enabled) {
            if ((c->tcsr & (M6803_TCSR_EOCI | M6803_TCSR_OCF)) == (M6803_TCSR_EOCI | M6803_TCSR_OCF)) {
                m6803_enter_irq(c, 0xFFF4u);
                return 1;
            }
            if ((c->tcsr & (M6803_TCSR_ETOI | M6803_TCSR_TOF)) == (M6803_TCSR_ETOI | M6803_TCSR_TOF)) {
                m6803_enter_irq(c, 0xFFF2u);
                return 1;
            }
        }
    }
    return 0;
}

void m6803_rti(M6803CPU *c) {
    c->cc = (uint8_t)(m6803_pull8(c) | 0xC0u);
    c->b  = m6803_pull8(c);
    c->a  = m6803_pull8(c);
    c->x  = m6803_pull16(c);
    c->pc = m6803_pull16(c);
}

void m6803_swi(M6803CPU *c) {
    m6803_push16(c, c->pc);
    m6803_push16(c, c->x);
    m6803_push8(c, c->a);
    m6803_push8(c, c->b);
    m6803_push8(c, c->cc);
    c->cc |= M6803_CC_I;
    c->pc = m6803_r16(c, 0xFFFAu);
}

void m6803_missing(M6803CPU *c, uint16_t pc, uint16_t from_pc) {
    c->missing_hit  = 1u;
    c->missing_pc   = pc;
    c->missing_from = from_pc;
    c->stop         = 1u;
}

static inline void set_nz8(M6803CPU *c, uint8_t v) {
    if (v == 0u) c->cc |= M6803_CC_Z;
    c->cc |= (uint8_t)((v & 0x80u) >> 4);
}

static inline void set_nz16(M6803CPU *c, uint16_t v) {
    if (v == 0u) c->cc |= M6803_CC_Z;
    c->cc |= (uint8_t)((v & 0x8000u) >> 12);
}

uint8_t m6803_add8(M6803CPU *c, uint8_t a, uint8_t b, uint8_t cin) {
    uint16_t r = (uint16_t)a + (uint16_t)b + (uint16_t)(cin & 1u);
    c->cc &= 0xD0u; /* clear H,N,Z,V,C */
    c->cc |= (uint8_t)(((a ^ b ^ r) & 0x10u) << 1);
    c->cc |= (uint8_t)(((a ^ b ^ r ^ (r >> 1)) & 0x80u) >> 6);
    c->cc |= (uint8_t)((r >> 8) & 1u);
    uint8_t res = (uint8_t)(r & 0xFFu);
    set_nz8(c, res);
    return res;
}

uint8_t m6803_sub8(M6803CPU *c, uint8_t a, uint8_t b, uint8_t cin) {
    uint16_t r = (uint16_t)a - (uint16_t)b - (uint16_t)(cin & 1u);
    c->cc &= 0xF0u; /* clear N,Z,V,C; H unaffected */
    c->cc |= (uint8_t)(((a ^ b ^ r ^ (r >> 1)) & 0x80u) >> 6);
    c->cc |= (uint8_t)((r >> 8) & 1u);
    uint8_t res = (uint8_t)(r & 0xFFu);
    set_nz8(c, res);
    return res;
}

uint16_t m6803_add16(M6803CPU *c, uint16_t a, uint16_t b) {
    uint32_t r = (uint32_t)a + (uint32_t)b;
    c->cc &= 0xF0u;
    c->cc |= (uint8_t)(((a ^ b ^ r ^ (r >> 1)) & 0x8000u) >> 14);
    c->cc |= (uint8_t)((r >> 16) & 1u);
    uint16_t res = (uint16_t)(r & 0xFFFFu);
    set_nz16(c, res);
    return res;
}

uint16_t m6803_sub16(M6803CPU *c, uint16_t a, uint16_t b) {
    uint32_t r = (uint32_t)a - (uint32_t)b;
    c->cc &= 0xF0u;
    c->cc |= (uint8_t)(((a ^ b ^ r ^ (r >> 1)) & 0x8000u) >> 14);
    c->cc |= (uint8_t)((r >> 16) & 1u);
    uint16_t res = (uint16_t)(r & 0xFFFFu);
    set_nz16(c, res);
    return res;
}

uint8_t m6803_neg8(M6803CPU *c, uint8_t a) {
    uint16_t r = (uint16_t)(0u - (uint16_t)a);
    c->cc &= 0xF0u;
    uint8_t res = (uint8_t)(r & 0xFFu);
    set_nz8(c, res);
    if (res == 0x80u) c->cc |= M6803_CC_V;
    if (res != 0x00u) c->cc |= M6803_CC_C;
    return res;
}

uint8_t m6803_com8(M6803CPU *c, uint8_t a) {
    uint8_t res = (uint8_t)(a ^ 0xFFu);
    c->cc &= 0xF0u;
    c->cc |= M6803_CC_C;
    set_nz8(c, res);
    return res;
}

uint8_t m6803_lsr8(M6803CPU *c, uint8_t a) {
    c->cc &= 0xF0u;
    if (a & 0x01u) c->cc |= (M6803_CC_C | M6803_CC_V);
    uint8_t res = (uint8_t)(a >> 1);
    if (res == 0u) c->cc |= M6803_CC_Z;
    return res;
}

uint8_t m6803_ror8(M6803CPU *c, uint8_t a) {
    uint8_t cin = (uint8_t)(c->cc & M6803_CC_C);
    c->cc &= 0xF0u;
    uint8_t cout = (uint8_t)(a & 1u);
    uint8_t res  = (uint8_t)((cin << 7) | (a >> 1));
    uint8_t n    = (uint8_t)((res >> 7) & 1u);
    c->cc |= cout;
    if (n ^ cout) c->cc |= M6803_CC_V;
    set_nz8(c, res);
    return res;
}

uint8_t m6803_asr8(M6803CPU *c, uint8_t a) {
    c->cc &= 0xF0u;
    uint8_t cout = (uint8_t)(a & 1u);
    uint8_t res  = (uint8_t)((a & 0x80u) | (a >> 1));
    uint8_t n    = (uint8_t)((res >> 7) & 1u);
    c->cc |= cout;
    if (n ^ cout) c->cc |= M6803_CC_V;
    set_nz8(c, res);
    return res;
}

uint8_t m6803_asl8(M6803CPU *c, uint8_t a) {
    c->cc &= 0xF0u;
    uint8_t cout = (uint8_t)((a >> 7) & 1u);
    uint8_t res  = (uint8_t)(a << 1);
    uint8_t n    = (uint8_t)((res >> 7) & 1u);
    c->cc |= cout;
    if (n ^ cout) c->cc |= M6803_CC_V;
    set_nz8(c, res);
    return res;
}

uint8_t m6803_rol8(M6803CPU *c, uint8_t a) {
    uint8_t cin = (uint8_t)(c->cc & M6803_CC_C);
    c->cc &= 0xF0u;
    uint8_t cout = (uint8_t)((a >> 7) & 1u);
    uint8_t res  = (uint8_t)((a << 1) | cin);
    uint8_t n    = (uint8_t)((res >> 7) & 1u);
    c->cc |= cout;
    if (n ^ cout) c->cc |= M6803_CC_V;
    set_nz8(c, res);
    return res;
}

uint8_t m6803_inc8(M6803CPU *c, uint8_t a) {
    uint8_t res = (uint8_t)(a + 1u);
    c->cc &= 0xF1u; /* preserve C */
    if (res == 0x80u) c->cc |= M6803_CC_V;
    set_nz8(c, res);
    return res;
}

uint8_t m6803_dec8(M6803CPU *c, uint8_t a) {
    uint8_t res = (uint8_t)(a - 1u);
    c->cc &= 0xF1u; /* preserve C */
    if (res == 0x7Fu) c->cc |= M6803_CC_V;
    set_nz8(c, res);
    return res;
}

void m6803_tst8(M6803CPU *c, uint8_t a) {
    c->cc &= 0xF0u;
    set_nz8(c, a);
}

uint8_t m6803_clr8(M6803CPU *c) {
    c->cc = (uint8_t)((c->cc & 0xF0u) | M6803_CC_Z);
    return 0u;
}

uint8_t m6803_nzv0_8(M6803CPU *c, uint8_t a) {
    c->cc &= 0xF1u; /* clear N,Z,V; preserve C */
    set_nz8(c, a);
    return a;
}

uint16_t m6803_nzv0_16(M6803CPU *c, uint16_t a) {
    c->cc &= 0xF1u;
    set_nz16(c, a);
    return a;
}

void m6803_lsrd(M6803CPU *c) {
    uint16_t d = m6803_get_d(c);
    c->cc &= 0xF0u;
    if (d & 1u) c->cc |= (M6803_CC_C | M6803_CC_V);
    d >>= 1;
    if (d == 0u) c->cc |= M6803_CC_Z;
    m6803_set_d(c, d);
}

void m6803_asld(M6803CPU *c) {
    uint16_t d = m6803_get_d(c);
    c->cc &= 0xF0u;
    uint8_t cout = (uint8_t)((d >> 15) & 1u);
    d = (uint16_t)(d << 1);
    uint8_t n = (uint8_t)((d >> 15) & 1u);
    c->cc |= cout;
    if (n ^ cout) c->cc |= M6803_CC_V;
    set_nz16(c, d);
    m6803_set_d(c, d);
}

void m6803_daa(M6803CPU *c) {
    uint8_t msn = (uint8_t)(c->a & 0xF0u);
    uint8_t lsn = (uint8_t)(c->a & 0x0Fu);
    uint8_t cf  = 0u;
    if (lsn > 9u || (c->cc & M6803_CC_H)) cf |= 0x06u;
    if (msn > 0x80u && lsn > 9u) cf |= 0x60u;
    if (msn > 0x90u || (c->cc & M6803_CC_C)) cf |= 0x60u;
    uint16_t t = (uint16_t)c->a + (uint16_t)cf;
    uint8_t keep_c = (uint8_t)((c->cc & M6803_CC_C) | ((t >> 8) & 1u));
    c->a = (uint8_t)(t & 0xFFu);
    c->cc &= 0xF0u;
    c->cc |= keep_c;
    set_nz8(c, c->a);
}

void m6803_mul(M6803CPU *c) {
    uint16_t r = (uint16_t)c->a * (uint16_t)c->b;
    m6803_set_d(c, r);
    c->cc &= (uint8_t)~M6803_CC_C;
    if (r & 0x0080u) c->cc |= M6803_CC_C;
}

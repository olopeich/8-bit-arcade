#include "m6809rt.h"

#include <stdio.h>
#include <string.h>

void m6809_map_pages(M6809CPU *c, uint8_t first_page, uint8_t last_page,
                     uint8_t r_flag, uint8_t w_flag) {
    for (unsigned p = first_page; p <= (unsigned)last_page; p++) {
        c->page_r_flags[p] = r_flag;
        c->page_w_flags[p] = w_flag;
    }
}

void m6809_reset(M6809CPU *c) {
    c->d.d = 0u;
    c->x = 0u;
    c->y = 0u;
    c->u = 0u;
    c->s = 0u;
    c->dp = 0u;
    c->cc = (uint8_t)(M6809_CC_I | M6809_CC_F);

    c->irq_line = 0u;
    c->irq_hold = 0u;
    c->firq_line = 0u;
    c->firq_hold = 0u;
    c->nmi_line = 0u;
    c->nmi_asserted = 0u;
    c->lds_encountered = 0u;
    c->sync_wait = 0u;
    c->cwai_wait = 0u;

    c->rom_bank = 0u;
    c->cycles = 0u;
    c->stop = 0;
    c->missing_hit = 0;
    c->missing_key = 0u;
    c->missing_from = 0u;
    c->last_key = 0u;

    c->pc = m6809_r16(c, M6809_VEC_RESET);
}

void m6809_set_irq(M6809CPU *c, int asserted) {
    c->irq_line = asserted ? 1u : 0u;
    c->irq_hold = 0u;
}

void m6809_hold_irq(M6809CPU *c) {
    c->irq_line = 1u;
    c->irq_hold = 1u;
}

void m6809_set_firq(M6809CPU *c, int asserted) {
    c->firq_line = asserted ? 1u : 0u;
    c->firq_hold = 0u;
}

void m6809_hold_firq(M6809CPU *c) {
    c->firq_line = 1u;
    c->firq_hold = 1u;
}

void m6809_set_nmi(M6809CPU *c, int asserted) {
    uint8_t line = asserted ? 1u : 0u;
    if (line && !c->nmi_line && c->lds_encountered) {
        c->nmi_asserted = 1u;
    }
    c->nmi_line = line;
}

void m6809_log_missing(M6809CPU *c, uint32_t key, uint32_t from_key) {
    c->missing_hit = 1;
    c->missing_key = key;
    c->missing_from = from_key;
    c->stop = 1;

    if (!c->missing_path || !c->missing_path[0]) {
        return;
    }
    FILE *fp = fopen(c->missing_path, "a");
    if (!fp) {
        return;
    }
    if (key > 0xFFFFu) {
        fprintf(fp, "0x%06X  # jump from 0x%06X\n", (unsigned)key, (unsigned)from_key);
    } else if (from_key > 0xFFFFu) {
        fprintf(fp, "0x%04X  # jump from 0x%06X\n", (unsigned)key, (unsigned)from_key);
    } else {
        fprintf(fp, "0x%04X  # jump from 0x%04X\n", (unsigned)key, (unsigned)from_key);
    }
    fclose(fp);
}

/* Exact MAME m6809.cpp:502-567 TFR/EXG register helpers */
static uint16_t read_tfr_exg_816(const M6809CPU *c, uint8_t reg) {
    switch (reg & 0x0Fu) {
        case  0: return c->d.d;
        case  1: return c->x;
        case  2: return c->y;
        case  3: return c->u;
        case  4: return c->s;
        case  5: return c->pc;
        case  8: return (uint16_t)(0xFF00u | c->d.a);
        case  9: return (uint16_t)(0xFF00u | c->d.b);
        case 10: return (uint16_t)(((uint16_t)c->cc << 8) | c->cc);
        case 11: return (uint16_t)(((uint16_t)c->dp << 8) | c->dp);
        default: return 0xFFFFu;
    }
}

static uint16_t read_exg_168(const M6809CPU *c, uint8_t reg) {
    switch (reg & 0x0Fu) {
        case  0: return c->d.d;
        case  1: return c->x;
        case  2: return c->y;
        case  3: return c->u;
        case  4: return c->s;
        case  5: return c->pc;
        case  8: return (uint16_t)(0xFF00u | c->d.a);
        case  9: return (uint16_t)(0xFF00u | c->d.b);
        case 10: return (uint16_t)(0xFF00u | c->cc);
        case 11: return (uint16_t)(0xFF00u | c->dp);
        default: return 0xFFFFu;
    }
}

static void write_exgtfr(M6809CPU *c, uint8_t reg, uint16_t val) {
    switch (reg & 0x0Fu) {
        case  0: c->d.d = val; break;
        case  1: c->x   = val; break;
        case  2: c->y   = val; break;
        case  3: c->u   = val; break;
        case  4: c->s   = val; c->lds_encountered = 1u; break;
        case  5: c->pc  = val; break;
        case  8: c->d.a = (uint8_t)val; break;
        case  9: c->d.b = (uint8_t)val; break;
        case 10: c->cc  = (uint8_t)val; break;
        case 11: c->dp  = (uint8_t)val; break;
        default: break;
    }
}

void m6809_tfr(M6809CPU *c, uint8_t postbyte) {
    uint16_t v = read_tfr_exg_816(c, (uint8_t)(postbyte >> 4));
    write_exgtfr(c, postbyte, v);
}

void m6809_exg(M6809CPU *c, uint8_t postbyte) {
    uint16_t r1, r2;
    if (postbyte & 0x80u) {
        r1 = read_tfr_exg_816(c, (uint8_t)(postbyte >> 4));
        r2 = read_tfr_exg_816(c, postbyte);
    } else {
        r1 = read_exg_168(c, (uint8_t)(postbyte >> 4));
        r2 = read_exg_168(c, postbyte);
    }
    write_exgtfr(c, postbyte, r1);
    write_exgtfr(c, (uint8_t)(postbyte >> 4), r2);
}

/* Exact MAME m6809.lst:394-487 push/pull order and byte cycle counts */
uint32_t m6809_push_regs(M6809CPU *c, uint16_t *sp, uint8_t mask, int is_s) {
    uint32_t bytes = 0u;
    if (mask & 0x80u) {
        m6809_w8(c, --(*sp), (uint8_t)(c->pc & 0xFFu));
        m6809_w8(c, --(*sp), (uint8_t)(c->pc >> 8));
        bytes += 2u;
    }
    if (mask & 0x40u) {
        uint16_t other = is_s ? c->u : c->s;
        m6809_w8(c, --(*sp), (uint8_t)(other & 0xFFu));
        m6809_w8(c, --(*sp), (uint8_t)(other >> 8));
        bytes += 2u;
    }
    if (mask & 0x20u) {
        m6809_w8(c, --(*sp), (uint8_t)(c->y & 0xFFu));
        m6809_w8(c, --(*sp), (uint8_t)(c->y >> 8));
        bytes += 2u;
    }
    if (mask & 0x10u) {
        m6809_w8(c, --(*sp), (uint8_t)(c->x & 0xFFu));
        m6809_w8(c, --(*sp), (uint8_t)(c->x >> 8));
        bytes += 2u;
    }
    if (mask & 0x08u) {
        m6809_w8(c, --(*sp), c->dp);
        bytes += 1u;
    }
    if (mask & 0x04u) {
        m6809_w8(c, --(*sp), c->d.b);
        bytes += 1u;
    }
    if (mask & 0x02u) {
        m6809_w8(c, --(*sp), c->d.a);
        bytes += 1u;
    }
    if (mask & 0x01u) {
        m6809_w8(c, --(*sp), c->cc);
        bytes += 1u;
    }
    return bytes;
}

uint32_t m6809_pull_regs(M6809CPU *c, uint16_t *sp, uint8_t mask, int is_s) {
    uint32_t bytes = 0u;
    if (mask & 0x01u) {
        c->cc = m6809_r8(c, (*sp)++);
        bytes += 1u;
    }
    if (mask & 0x02u) {
        c->d.a = m6809_r8(c, (*sp)++);
        bytes += 1u;
    }
    if (mask & 0x04u) {
        c->d.b = m6809_r8(c, (*sp)++);
        bytes += 1u;
    }
    if (mask & 0x08u) {
        c->dp = m6809_r8(c, (*sp)++);
        bytes += 1u;
    }
    if (mask & 0x10u) {
        uint8_t hi = m6809_r8(c, (*sp)++);
        uint8_t lo = m6809_r8(c, (*sp)++);
        c->x = (uint16_t)(((uint16_t)hi << 8) | lo);
        bytes += 2u;
    }
    if (mask & 0x20u) {
        uint8_t hi = m6809_r8(c, (*sp)++);
        uint8_t lo = m6809_r8(c, (*sp)++);
        c->y = (uint16_t)(((uint16_t)hi << 8) | lo);
        bytes += 2u;
    }
    if (mask & 0x40u) {
        uint8_t hi = m6809_r8(c, (*sp)++);
        uint8_t lo = m6809_r8(c, (*sp)++);
        uint16_t v = (uint16_t)(((uint16_t)hi << 8) | lo);
        if (is_s) {
            c->u = v;
        } else {
            c->s = v;
            c->lds_encountered = 1u;
        }
        bytes += 2u;
    }
    if (mask & 0x80u) {
        uint8_t hi = m6809_r8(c, (*sp)++);
        uint8_t lo = m6809_r8(c, (*sp)++);
        c->pc = (uint16_t)(((uint16_t)hi << 8) | lo);
        bytes += 2u;
    }
    return bytes;
}

uint32_t m6809_rti(M6809CPU *c) {
    c->cc = m6809_r8(c, c->s++);
    if (c->cc & M6809_CC_E) {
        (void)m6809_pull_regs(c, &c->s, 0xFEu, 1);
        return 15u;
    }
    (void)m6809_pull_regs(c, &c->s, 0x80u, 1);
    return 6u;
}

uint32_t m6809_swi(M6809CPU *c) {
    c->cc |= M6809_CC_E;
    (void)m6809_push_regs(c, &c->s, 0xFFu, 1);
    c->cc |= (uint8_t)(M6809_CC_I | M6809_CC_F);
    c->pc = m6809_r16(c, M6809_VEC_SWI);
    return 19u;
}

uint32_t m6809_swi2(M6809CPU *c) {
    c->cc |= M6809_CC_E;
    (void)m6809_push_regs(c, &c->s, 0xFFu, 1);
    c->pc = m6809_r16(c, M6809_VEC_SWI2);
    return 20u;
}

uint32_t m6809_swi3(M6809CPU *c) {
    c->cc |= M6809_CC_E;
    (void)m6809_push_regs(c, &c->s, 0xFFu, 1);
    c->pc = m6809_r16(c, M6809_VEC_SWI3);
    return 20u;
}

uint32_t m6809_cwai(M6809CPU *c, uint8_t imm) {
    c->cc = (uint8_t)((c->cc & imm) | M6809_CC_E);
    (void)m6809_push_regs(c, &c->s, 0xFFu, 1);
    c->cwai_wait = 1u;
    return 20u;
}

static uint16_t pending_vector(const M6809CPU *c) {
    if (c->nmi_asserted) {
        return M6809_VEC_NMI;
    }
    if (!(c->cc & M6809_CC_F) && c->firq_line) {
        return M6809_VEC_FIRQ;
    }
    if (!(c->cc & M6809_CC_I) && c->irq_line) {
        return M6809_VEC_IRQ;
    }
    return 0u;
}

int m6809_check_irq(M6809CPU *c) {
    /* SYNC wakes on any asserted interrupt line, even if masked */
    if (c->sync_wait) {
        if (!c->nmi_asserted && !c->firq_line && !c->irq_line) {
            return 0;
        }
        c->sync_wait = 0u;
        c->cycles += 1u;
    }

    uint16_t vec = pending_vector(c);
    if (vec == 0u) {
        return 0;
    }

    if (c->cwai_wait) {
        c->cwai_wait = 0u;
        if (vec == M6809_VEC_NMI) {
            c->nmi_asserted = 0u;
            c->cc |= (uint8_t)(M6809_CC_I | M6809_CC_F);
        } else if (vec == M6809_VEC_FIRQ) {
            c->cc |= (uint8_t)(M6809_CC_I | M6809_CC_F);
            if (c->firq_hold) {
                c->firq_line = 0u;
                c->firq_hold = 0u;
            }
        } else {
            c->cc |= M6809_CC_I;
            if (c->irq_hold) {
                c->irq_line = 0u;
                c->irq_hold = 0u;
            }
        }
        c->pc = m6809_r16(c, vec);
        c->cycles += 4u;
        return 1;
    }

    if (vec == M6809_VEC_NMI) {
        c->nmi_asserted = 0u;
        c->cc |= M6809_CC_E;
        (void)m6809_push_regs(c, &c->s, 0xFFu, 1);
        c->cc |= (uint8_t)(M6809_CC_I | M6809_CC_F);
        c->pc = m6809_r16(c, M6809_VEC_NMI);
        c->cycles += 19u;
        return 1;
    }
    if (vec == M6809_VEC_FIRQ) {
        c->cc &= (uint8_t)~M6809_CC_E;
        (void)m6809_push_regs(c, &c->s, 0x81u, 1);
        c->cc |= (uint8_t)(M6809_CC_I | M6809_CC_F);
        if (c->firq_hold) {
            c->firq_line = 0u;
            c->firq_hold = 0u;
        }
        c->pc = m6809_r16(c, M6809_VEC_FIRQ);
        c->cycles += 10u;
        return 1;
    }
    /* IRQ */
    c->cc |= M6809_CC_E;
    (void)m6809_push_regs(c, &c->s, 0xFFu, 1);
    c->cc |= M6809_CC_I;
    if (c->irq_hold) {
        c->irq_line = 0u;
        c->irq_hold = 0u;
    }
    c->pc = m6809_r16(c, M6809_VEC_IRQ);
    c->cycles += 19u;
    return 1;
}

/* =====================================================================
 * Konami 052001 (custom HD6309 derivative) helpers
 * ===================================================================== */

static uint16_t read_konami_exgtfr(const M6809CPU *c, uint8_t reg) {
    switch (reg & 0x07u) {
        case 0: return (uint16_t)(c->d.a | 0x1000u);
        case 1: return c->d.d;
        case 2: return c->x;
        case 3: return c->y;
        case 4: return 0u; /* DP (unused/hidden low byte in MAME konami.cpp) */
        case 5: return c->u;
        case 6: return c->s;
        case 7: return c->pc;
        default: return 0u;
    }
}

static void write_konami_exgtfr(M6809CPU *c, uint8_t reg, uint16_t val) {
    switch (reg & 0x07u) {
        case 0: c->d.a = (uint8_t)val; break;
        case 1: c->d.b = (uint8_t)val; break;
        case 2: c->x   = val; break;
        case 3: c->y   = val; break;
        case 4: break;
        case 5: c->u   = val; break;
        case 6: c->s   = val; c->lds_encountered = 1u; break;
        case 7: c->pc  = val; break;
        default: break;
    }
}

void m6809_konami_exgtfr(M6809CPU *c, uint8_t param) {
    uint16_t src_val = read_konami_exgtfr(c, param);
    if ((param & 0x80u) == 0u) {
        uint16_t dst_val = read_konami_exgtfr(c, (uint8_t)(param >> 4));
        write_konami_exgtfr(c, param, dst_val);
    }
    write_konami_exgtfr(c, (uint8_t)(param >> 4), src_val);
}

void m6809_konami_lmul(M6809CPU *c) {
    uint32_t r = (uint32_t)c->x * (uint32_t)c->y;
    c->x = (uint16_t)(r >> 16);
    c->y = (uint16_t)(r & 0xFFFFu);
    if (r == 0u) c->cc |= M6809_CC_Z; else c->cc &= (uint8_t)~M6809_CC_Z;
    if (r & 0x8000u) c->cc |= M6809_CC_C; else c->cc &= (uint8_t)~M6809_CC_C;
}

void m6809_konami_divx(M6809CPU *c) {
    uint16_t q = 0u;
    uint8_t rem = 0u;
    if (c->d.b != 0u) {
        q   = (uint16_t)(c->x / c->d.b);
        rem = (uint8_t)(c->x % c->d.b);
    }
    c->x   = q;
    c->d.b = rem;
    if (q == 0u) c->cc |= M6809_CC_Z; else c->cc &= (uint8_t)~M6809_CC_Z;
    if (q & 0x0080u) c->cc |= M6809_CC_C; else c->cc &= (uint8_t)~M6809_CC_C;
}

void m6809_konami_move(M6809CPU *c) {
    uint8_t b = m6809_r8(c, c->y++);
    m6809_w8(c, c->x++, b);
    c->u--;
}

void m6809_konami_bmove(M6809CPU *c) {
    while (c->u != 0u) {
        uint8_t b = m6809_r8(c, c->y++);
        m6809_w8(c, c->x++, b);
        c->u--;
        c->cycles += 2u;
    }
}

void m6809_konami_bset(M6809CPU *c) {
    while (c->u != 0u) {
        m6809_w8(c, c->x++, c->d.a);
        c->u--;
        c->cycles += 2u;
    }
}

void m6809_konami_bsetw(M6809CPU *c) {
    while (c->u != 0u) {
        m6809_w8(c, c->x++, c->d.a);
        m6809_w8(c, c->x++, c->d.b);
        c->u--;
        c->cycles += 3u;
    }
}

uint16_t m6809_lsrdi(M6809CPU *c, uint16_t v, uint8_t count) {
    uint8_t n = count;
    while ((n-- & 0x0Fu) != 0u) {
        c->cycles += 1u;
        v = m6809_lsr16(c, v);
    }
    return v;
}

uint16_t m6809_rordi(M6809CPU *c, uint16_t v, uint8_t count) {
    uint8_t n = count;
    while ((n-- & 0x0Fu) != 0u) {
        c->cycles += 1u;
        v = m6809_ror16(c, v);
    }
    return v;
}

uint16_t m6809_asrdi(M6809CPU *c, uint16_t v, uint8_t count) {
    uint8_t n = count;
    while ((n-- & 0x0Fu) != 0u) {
        c->cycles += 1u;
        v = m6809_asr16(c, v);
    }
    return v;
}

uint16_t m6809_asldi(M6809CPU *c, uint16_t v, uint8_t count) {
    uint8_t n = count;
    while ((n-- & 0x0Fu) != 0u) {
        c->cycles += 1u;
        v = m6809_asl16(c, v);
    }
    return v;
}

uint16_t m6809_roldi(M6809CPU *c, uint16_t v, uint8_t count) {
    uint8_t n = count;
    while ((n-- & 0x0Fu) != 0u) {
        c->cycles += 1u;
        uint8_t old_c = (uint8_t)(c->cc & M6809_CC_C);
        uint32_t r = ((uint32_t)v << 1) | (old_c ? 1u : 0u);
        v = m6809_set_flags16(c, M6809_CC_N | M6809_CC_Z | M6809_CC_V, v, v, r);
        c->cc = (uint8_t)((c->cc & ~M6809_CC_C) | ((r & 0x10000u) ? M6809_CC_C : 0u));
    }
    return v;
}

#include "m6502rt.h"

#include <stdio.h>

void m6502_reset(M6502CPU *c) {
    c->sp           = 0xFDu;
    c->p            = (uint8_t)(M6502_P_U | M6502_P_I);
    c->nmi_line     = 0u;
    c->nmi_pending  = 0u;
    c->irq_line     = 0u;
    c->stop         = 0;
    c->missing_hit  = 0;
    c->missing_pc   = 0u;
    c->missing_from = 0u;
    c->last_pc      = 0u;
    c->pc           = m6502_r16(c, M6502_VEC_RESET);
    c->cycles       = 7u;
}

void m6502_map_pages(M6502CPU *c, uint8_t first_page, uint8_t last_page,
                     uint8_t r_flag, uint8_t w_flag) {
    for (unsigned p = first_page; p <= last_page; p++) {
        c->page_r_flags[p] = r_flag;
        c->page_w_flags[p] = w_flag;
    }
}

void m6502_set_nmi(M6502CPU *c, int asserted) {
    uint8_t state = asserted ? 1u : 0u;
    if (state && !c->nmi_line) {
        c->nmi_pending = 1u;
    }
    c->nmi_line = state;
}

void m6502_set_irq(M6502CPU *c, int asserted) {
    c->irq_line = asserted ? 1u : 0u;
}

void m6502_take_nmi(M6502CPU *c) {
    c->nmi_pending = 0u;
    m6502_push(c, (uint8_t)(c->pc >> 8));
    m6502_push(c, (uint8_t)(c->pc & 0xFFu));
    m6502_push(c, (uint8_t)((c->p & ~M6502_P_B) | M6502_P_U));
    c->p |= M6502_P_I;
    c->pc = m6502_r16(c, M6502_VEC_NMI);
    c->cycles += 7u;
}

void m6502_take_irq(M6502CPU *c) {
    m6502_push(c, (uint8_t)(c->pc >> 8));
    m6502_push(c, (uint8_t)(c->pc & 0xFFu));
    m6502_push(c, (uint8_t)((c->p & ~M6502_P_B) | M6502_P_U));
    c->p |= M6502_P_I;
    c->pc = m6502_r16(c, M6502_VEC_IRQ);
    c->cycles += 7u;
}

void m6502_take_brk(M6502CPU *c, uint16_t next_pc) {
    m6502_push(c, (uint8_t)(next_pc >> 8));
    m6502_push(c, (uint8_t)(next_pc & 0xFFu));
    m6502_push(c, (uint8_t)(c->p | M6502_P_B | M6502_P_U));
    c->p |= M6502_P_I;
    c->pc = m6502_r16(c, M6502_VEC_IRQ);
    c->cycles += 7u;
}

void m6502_log_missing(M6502CPU *c, uint16_t pc, uint16_t from_pc) {
    c->missing_hit  = 1;
    c->missing_pc   = pc;
    c->missing_from = from_pc;
    c->stop         = 1;
    if (c->missing_path && c->missing_path[0] != '\0') {
        FILE *fp = fopen(c->missing_path, "a");
        if (fp) {
            fprintf(fp, "0x%04X  # from 0x%04X\n", (unsigned)pc, (unsigned)from_pc);
            fclose(fp);
        }
    }
}

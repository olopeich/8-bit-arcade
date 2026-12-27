#include "s2650rt.h"

#include <stdio.h>
#include <string.h>

/* Clean-room Signetics 2650 runtime implementation (BSD-3-Clause).
 * Reference specification: MAME src/devices/cpu/s2650/s2650.cpp.
 */

void s2650_reset(S2650CPU *c) {
    memset(c->r, 0, sizeof(c->r));
    memset(c->ras, 0, sizeof(c->ras));
    c->pc           = 0u;
    c->halted       = 0u;
    c->irq_line     = 0u;
    c->cycles       = 0u;
    c->stop         = 0;
    c->missing_hit  = 0;
    c->missing_pc   = 0u;
    c->missing_from = 0u;
    c->last_pc      = 0u;
    c->psl          = (uint8_t)(S2650_PSL_COM | S2650_PSL_WC);
    /* Force FLAG transition callback on reset to match MAME device_reset() */
    c->psu          = 0xFFu;
    s2650_set_psu(c, 0u);
}

void s2650_map_pages(S2650CPU *c, uint8_t first_page, uint8_t last_page,
                     uint8_t r_flag, uint8_t w_flag) {
    if (last_page >= 128u) {
        last_page = 127u;
    }
    for (unsigned p = first_page; p <= last_page; p++) {
        c->page_r_flags[p] = r_flag;
        c->page_w_flags[p] = w_flag;
    }
}

void s2650_set_irq(S2650CPU *c, int asserted) {
    c->irq_line = asserted ? 1u : 0u;
}

int s2650_take_irq(S2650CPU *c) {
    if (!c->irq_line || (c->psu & S2650_PSU_II)) {
        return 0;
    }
    if (c->halted) {
        c->halted = 0u;
        c->pc = (uint16_t)((c->pc & S2650_PAGE) | ((c->pc + 1u) & S2650_PMSK));
    }

    uint8_t vector = c->intack ? c->intack(c) : 0u;
    int8_t disp = (int8_t)(vector & 0x7Fu);
    if (disp & 0x40) {
        disp = (int8_t)(disp | 0x80);
    }
    uint16_t ea = (uint16_t)((int)disp & (int)S2650_PMSK);
    c->cycles += 9u; /* ZBSR timing */
    if (vector & 0x80u) {
        ea = s2650_r15_ind(c, ea);
    }

    s2650_push_ras(c, c->pc);
    s2650_set_psu(c, (uint8_t)(c->psu | S2650_PSU_II));
    c->pc = ea;
    return 1;
}

void s2650_log_missing(S2650CPU *c, uint16_t pc, uint16_t from_pc) {
    c->missing_hit  = 1;
    c->missing_pc   = (uint16_t)(pc & S2650_AMSK);
    c->missing_from = (uint16_t)(from_pc & S2650_AMSK);
    c->stop         = 1;
    if (c->missing_path && c->missing_path[0] != '\0') {
        FILE *fp = fopen(c->missing_path, "a");
        if (fp) {
            fprintf(fp, "0x%04X  # from 0x%04X\n",
                    (unsigned)(pc & S2650_AMSK),
                    (unsigned)(from_pc & S2650_AMSK));
            fclose(fp);
        }
    }
}

#include "s2636.h"

#include <string.h>

/* Clean-room Signetics 2636 PVI implementation (BSD-3-Clause).
 * Reference specification: MAME src/devices/machine/s2636.cpp.
 */

enum {
    OBJ_COUNT        = 4,
    OBJ_WIDTH        = 8,
    OBJ_HEIGHT       = 10,
    OFFS_HC          = 0x0A,
    OFFS_HCB         = 0x0B,
    OFFS_VC          = 0x0C,
    OFFS_VCB         = 0x0D,
    OFFS_VBAR_DEF    = 0x80,
    OFFS_HBAR_DEF    = 0xA8,
    REG_OBJ_SIZE     = 0xC0,
    REG_OBJ_CLR12    = 0xC1,
    REG_OBJ_CLR34    = 0xC2,
    REG_SCORE_FMT    = 0xC3,
    REG_BG_ENB_CLR   = 0xC6,
    REG_SCORE_12     = 0xC8,
    REG_SCORE_34     = 0xC9,
    REG_COL_BG_CMPL  = 0xCA,
    REG_VBL_COL_OBJ  = 0xCB,
    SCORE_DIGITS     = 4,
    SCORE_HEIGHT     = 20,
    BG_START_X       = 32,
    BG_START_Y       = 20,
    BG_WIDTH         = 128,
    BG_HEIGHT        = 200
};

static const int k_obj_offs[OBJ_COUNT] = { 0x00, 0x10, 0x20, 0x40 };
static const int k_score_x[2][SCORE_DIGITS] = {
    { 48, 64, 96, 112 },
    { 48, 64, 80, 96 }
};
static const int k_score_y[2] = { 20, 200 };

static const uint16_t k_score_font[16][5] = {
    { 0x0FFF, 0x0F0F, 0x0F0F, 0x0F0F, 0x0FFF },
    { 0x0F00, 0x0F00, 0x0F00, 0x0F00, 0x0F00 },
    { 0x0FFF, 0x0F00, 0x0FFF, 0x000F, 0x0FFF },
    { 0x0FFF, 0x0F00, 0x0FFF, 0x0F00, 0x0FFF },
    { 0x0F0F, 0x0F0F, 0x0FFF, 0x0F00, 0x0F00 },
    { 0x0FFF, 0x000F, 0x0FFF, 0x0F00, 0x0FFF },
    { 0x0FFF, 0x000F, 0x0FFF, 0x0F0F, 0x0FFF },
    { 0x0FFF, 0x0F00, 0x0F00, 0x0F00, 0x0F00 },
    { 0x0FFF, 0x0F0F, 0x0FFF, 0x0F0F, 0x0FFF },
    { 0x0FFF, 0x0F0F, 0x0FFF, 0x0F00, 0x0FFF },
    { 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0 },
    { 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0 },
    { 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0 }
};

static inline uint8_t mask_offset(uint8_t off) {
    return (off >= 0xC0u) ? (uint8_t)(off & 0xCFu) : off;
}

static inline int obj_scale(const S2636 *s, int i) {
    return (s->regs[REG_OBJ_SIZE] >> (i * 2)) & 0x03;
}

static inline uint8_t obj_color(const S2636 *s, int i) {
    uint8_t reg = s->regs[REG_OBJ_CLR12 + (i >> 1)];
    return (uint8_t)((reg >> ((i & 1) ? 0 : 3)) & 0x07u);
}

static inline int score_digit(const S2636 *s, int i) {
    uint8_t reg = s->regs[REG_SCORE_12 + (i >> 1)];
    return (reg >> ((i & 1) ? 0 : 4)) & 0x0F;
}

void s2636_init(S2636 *s, int x_offset, int y_offset) {
    memset(s->regs, 0, sizeof(s->regs));
    s->x_offset = x_offset;
    s->y_offset = y_offset;
}

void s2636_reset(S2636 *s) {
    memset(s->regs, 0, sizeof(s->regs));
}

uint8_t s2636_read(S2636 *s, uint8_t offset) {
    uint8_t off = mask_offset(offset);
    uint8_t data = s->regs[off];
    if (off == REG_COL_BG_CMPL || off == REG_VBL_COL_OBJ) {
        s->regs[off] = 0u;
    }
    return data;
}

void s2636_write(S2636 *s, uint8_t offset, uint8_t data) {
    s->regs[mask_offset(offset)] = data;
}

void s2636_update(S2636 *s, uint8_t bitmap[256][256]) {
    const int min_x = 0;
    const int max_x = 239;
    const int min_y = 8;
    const int max_y = 255;

    int obj_cnt[OBJ_COUNT];
    uint8_t obj_disp[OBJ_COUNT];
    uint8_t obj_dup[OBJ_COUNT];

    for (int i = 0; i < OBJ_COUNT; i++) {
        obj_cnt[i] = (int)s->regs[k_obj_offs[i] + OFFS_VC] + s->y_offset;
        obj_disp[i] = 0u;
        obj_dup[i] = 0u;
    }

    s->regs[REG_COL_BG_CMPL] = 0u;
    s->regs[REG_VBL_COL_OBJ] = 0u;

    for (int y = min_y; y <= max_y; y++) {
        int vis_line = y - min_y;
        uint8_t *row = bitmap[y];
        memset(row, 0, 256);

        for (int i = 0; i < OBJ_COUNT; i++) {
            if (obj_cnt[i] == 0) {
                obj_cnt[i] = OBJ_HEIGHT << 3;
                obj_disp[i] = 1u;
            }

            if (obj_disp[i]) {
                int obj_inc = 1 << (3 - obj_scale(s, i));
                obj_cnt[i] -= obj_inc;

                uint8_t obj_bits = s->regs[k_obj_offs[i] + OBJ_HEIGHT - 1 - (obj_cnt[i] >> 3)];
                uint8_t obj_clr = (uint8_t)(obj_color(s, i) | 0x08u | (0x10u << i));

                int obj_h_cnt = (int)s->regs[k_obj_offs[i] + (obj_dup[i] ? OFFS_HCB : OFFS_HC)] + s->x_offset;
                for (int x = 0, screen_col = min_x + obj_h_cnt;
                     x < (OBJ_WIDTH << 3) && screen_col <= max_x;
                     x += obj_inc, screen_col++) {
                    if (screen_col >= min_x && (((obj_bits << (x >> 3)) & 0x80u) != 0u)) {
                        row[screen_col] |= obj_clr;
                    }
                }

                if (obj_cnt[i] == 0) {
                    s->regs[REG_COL_BG_CMPL] |= (uint8_t)(0x01u << (3 - i));
                    obj_cnt[i] = 1 + (int)s->regs[k_obj_offs[i] + OFFS_VCB];
                    obj_disp[i] = 0u;
                    obj_dup[i] = 1u;
                }
            } else {
                obj_cnt[i]--;
            }
        }

        /* Score display */
        uint8_t bg_clr = (uint8_t)(s->regs[REG_BG_ENB_CLR] & 0x07u);
        int score_row = vis_line - s->y_offset - k_score_y[s->regs[REG_SCORE_FMT] & 1u];
        if (score_row >= 0 && score_row < SCORE_HEIGHT) {
            const int *sx_arr = k_score_x[(s->regs[REG_SCORE_FMT] >> 1) & 1u];
            for (int i = 0; i < SCORE_DIGITS; i++) {
                uint16_t bits = k_score_font[score_digit(s, i)][score_row >> 2];
                int col = min_x + sx_arr[i] + s->x_offset;
                while (bits && col <= max_x) {
                    if ((bits & 1u) && col >= min_x) {
                        row[col] |= (uint8_t)(bg_clr | 0x08u);
                    }
                    bits >>= 1;
                    col++;
                }
            }
        }

        /* Background pattern & collisions */
        int bg_enable = (s->regs[REG_BG_ENB_CLR] & 0x08u) != 0u;
        int bg_row = vis_line - s->y_offset - BG_START_Y;
        int bg_draw = bg_enable && (bg_row >= 0) && (bg_row < BG_HEIGHT);
        uint16_t bg_vbar_bits = 0u;
        uint8_t bg_hbar_bits = 0u;
        int bg_hbar_width = 1;
        if (bg_draw) {
            int bg_vbar_offs = OFFS_VBAR_DEF + ((bg_row / 20) << 2) + (((bg_row % 20) >= 2) ? 2 : 0);
            int bg_hbar_offs = OFFS_HBAR_DEF + (bg_row / 40);
            bg_vbar_bits = (uint16_t)(((uint16_t)s->regs[bg_vbar_offs] << 8) | s->regs[bg_vbar_offs + 1]);
            bg_hbar_bits = s->regs[bg_hbar_offs];
            int stretch_bit = (((bg_row % 40) >= 20) ? 3 : 0) +
                              (((bg_row % 20) >= 11) ? 2 : (((bg_row % 20) >= 2) ? 1 : 0));
            int stretch = (bg_hbar_bits & (1u << stretch_bit)) != 0u;
            bg_hbar_width = stretch ? 8 :
                            ((bg_hbar_bits & 0xC0u) == 0xC0u) ? 4 :
                            ((bg_hbar_bits & 0xC0u) == 0x40u) ? 2 : 1;
        }
        uint8_t scrn_clr = bg_enable ? (uint8_t)((s->regs[REG_BG_ENB_CLR] >> 4) & 0x07u) : 0u;

        for (int col = min_x, x = 0; col <= max_x; col++, x++) {
            uint8_t p = row[col];
            if ((p & 0x10u) && (p & 0x20u)) s->regs[REG_VBL_COL_OBJ] |= 0x20u;
            if ((p & 0x10u) && (p & 0x40u)) s->regs[REG_VBL_COL_OBJ] |= 0x10u;
            if ((p & 0x10u) && (p & 0x80u)) s->regs[REG_VBL_COL_OBJ] |= 0x08u;
            if ((p & 0x20u) && (p & 0x40u)) s->regs[REG_VBL_COL_OBJ] |= 0x04u;
            if ((p & 0x20u) && (p & 0x80u)) s->regs[REG_VBL_COL_OBJ] |= 0x02u;
            if ((p & 0x40u) && (p & 0x80u)) s->regs[REG_VBL_COL_OBJ] |= 0x01u;

            if (bg_draw) {
                int bg_col = x - s->x_offset - BG_START_X;
                if (bg_col >= 0 && bg_col < BG_WIDTH) {
                    int bg_hit = (bg_vbar_bits & (1u << (15 - (bg_col >> 3)))) != 0u;
                    if (bg_hit && (bg_col & 7) < bg_hbar_width) {
                        if (p & 0x10u) s->regs[REG_COL_BG_CMPL] |= 0x80u;
                        if (p & 0x20u) s->regs[REG_COL_BG_CMPL] |= 0x40u;
                        if (p & 0x40u) s->regs[REG_COL_BG_CMPL] |= 0x20u;
                        if (p & 0x80u) s->regs[REG_COL_BG_CMPL] |= 0x10u;
                        if (!(p & 0x08u)) {
                            p = bg_clr;
                        }
                    } else if (!(p & 0x08u)) {
                        p = scrn_clr;
                    }
                } else if (!(p & 0x08u)) {
                    p = scrn_clr;
                }
            } else if (!(p & 0x08u)) {
                p = scrn_clr;
            }

            row[col] = (uint8_t)(p & 0x0Fu);
        }
    }
}

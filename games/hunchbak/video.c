#include "video.h"

#include <stdio.h>
#include <string.h>

/* Clean-room Century CVS video renderer for Hunchback (set 1) (BSD-3-Clause).
 * Reference specification: MAME src/mame/misc/cvs.cpp.
 */

#define CVS_MAX_STARS 0x800u

typedef struct {
    uint16_t x;
    uint16_t y;
} CvsStar;

static uint8_t  g_ctab[256][8];
static uint32_t g_palette[16];
static uint8_t  g_bg[256][256];
static uint8_t  g_col_bg[256][256];
static uint8_t  g_scol_bg[256][256];
static uint8_t  g_s2636_bmp[3][256][256];
static uint8_t  g_scr_pen[256][256];
static CvsStar  g_stars[CVS_MAX_STARS];
static uint16_t g_total_stars = 0u;
static uint32_t g_fb[HUNCHBAK_FB_W * HUNCHBAK_FB_H];

static inline uint32_t pal2bit(uint32_t v) {
    v &= 3u;
    return (v << 6) | (v << 4) | (v << 2) | v;
}

static inline uint32_t pal3bit(uint32_t v) {
    v &= 7u;
    return (v << 5) | (v << 2) | (v >> 1);
}

static void init_stars(void) {
    uint32_t gen = 0u;
    g_total_stars = 0u;
    for (int y = 0; y < 256; y++) {
        for (int x = 0; x < 480; x++) {
            gen <<= 1;
            uint32_t bit = ((~gen >> 17) ^ (gen >> 5)) & 1u;
            gen |= bit;
            if ((gen & 0x100FEu) == 0xFEu && g_total_stars < CVS_MAX_STARS) {
                g_stars[g_total_stars].x = (uint16_t)x;
                g_stars[g_total_stars].y = (uint16_t)y;
                g_total_stars++;
            }
        }
    }
}

void hunchbak_video_init(const HunchbakHW *hw) {
    for (int attr = 0; attr < 256; attr++) {
        for (int pix = 0; pix < 8; pix++) {
            uint8_t entry = hw->color_prom[(pix << 8) | attr] & 0x07u;
            /* Swap bits 0 and 2 per MAME cvs_state::palette() */
            uint8_t swapped = (uint8_t)(((entry & 1u) << 2) | (entry & 2u) | ((entry >> 2) & 1u));
            g_ctab[attr][pix] = swapped;
        }
    }
    init_stars();
    memset(g_fb, 0, sizeof(g_fb));
}

static void update_palette(const HunchbakHW *hw) {
    for (int i = 0; i < 16; i++) {
        uint8_t inv = (uint8_t)~hw->palette_ram[i];
        uint32_t r = pal2bit(inv & 0x03u);
        uint32_t g = pal3bit((inv >> 2) & 0x07u);
        uint32_t b = pal3bit((inv >> 5) & 0x07u);
        g_palette[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
}

void hunchbak_video_render(HunchbakHW *hw) {
    static const int k_ram_start[4] = { 0xE0, 0xC0, 0x100, 0x80 };
    const int split = k_ram_start[hw->char_bank_mode & 3u];

    update_palette(hw);

    /* 1. Render 32x32 3-bpp background & collision map */
    for (int offs = 0; offs < 0x0400; offs++) {
        uint8_t code = hw->video_ram[offs];
        uint8_t color = hw->color_ram[offs];
        int tx = (offs & 31) << 3;
        int ty = (offs >> 5) << 3;

        const uint8_t *src_base;
        if ((int)code < split) {
            src_base = hw->tiles_rom;
        } else {
            src_base = hw->char_ram;
        }

        /* MAME charlayout: planeoffset = {0, 0x800*8, 0x1000*8} => plane 0 is MSB (bit 2) */
        const uint8_t *p0 = src_base + 0x0000u + (code << 3);
        const uint8_t *p1 = src_base + 0x0800u + (code << 3);
        const uint8_t *p2 = src_base + 0x1000u + (code << 3);

        uint8_t col_mask = 0u;
        if (color & 0x80u) {
            col_mask = 0x06u;
        } else if ((color & 0x03u) == 0x03u) {
            col_mask = 0x04u;
        } else if ((color & 0x01u) == 0u) {
            col_mask = 0x02u;
        }

        for (int py = 0; py < 8; py++) {
            uint8_t b0 = p0[py];
            uint8_t b1 = p1[py];
            uint8_t b2 = p2[py];
            uint8_t *dst_bg = &g_bg[ty + py][tx];
            uint8_t *dst_co = &g_col_bg[ty + py][tx];
            for (int px = 0; px < 8; px++) {
                int sh = 7 - px;
                uint8_t pix = (uint8_t)((((b0 >> sh) & 1u) << 2) |
                                        (((b1 >> sh) & 1u) << 1) |
                                         ((b2 >> sh) & 1u));
                dst_bg[px] = g_ctab[color][pix];
                dst_co[px] = (uint8_t)((pix & col_mask) != 0u ? 1u : 0u);
            }
        }
    }

    /* 2. Apply 8-region vertical scroll (regions 1..5 use scroll_reg) */
    const int scroll_reg = (int)hw->scroll_reg;
    for (int y = 8; y < 256; y++) {
        for (int x = 0; x < 240; x++) {
            int region = x >> 5;
            int sy = (region >= 1 && region <= 5) ? ((y - scroll_reg) & 0xFF) : y;
            g_scr_pen[y][x] = g_bg[sy][x];
            g_scol_bg[y][x] = g_col_bg[sy][x];
        }
    }

    /* 3. Update 3x Signetics 2636 PVI chips */
    for (int i = 0; i < 3; i++) {
        s2636_update(&hw->s2636[i], g_s2636_bmp[i]);
    }

    /* 4. Bullet hardware & collisions */
    for (int y = 8; y < 256; y++) {
        uint8_t b = hw->bullet_ram[y];
        if (b != 0u) {
            for (int ct = 0; ct < 4; ct++) {
                int bx = 255 - 7 - (int)b - ct;
                if (bx >= 0 && bx < 240) {
                    if (g_s2636_bmp[0][y][bx] != 0u ||
                        g_s2636_bmp[1][y][bx] != 0u ||
                        g_s2636_bmp[2][y][bx] != 0u) {
                        hw->collision |= 0x08u;
                    }
                    if (g_scol_bg[y][bx]) {
                        hw->collision |= 0x80u;
                    }
                    g_scr_pen[y][bx] = 7u; /* BULLET_STAR_PEN -> indirect 7 */
                }
            }
        }
    }

    /* 5. Mix S2636 sprites + sprite/sprite & sprite/background collisions */
    for (int y = 8; y < 256; y++) {
        for (int x = 0; x < 240; x++) {
            uint8_t p0 = g_s2636_bmp[0][y][x];
            uint8_t p1 = g_s2636_bmp[1][y][x];
            uint8_t p2 = g_s2636_bmp[2][y][x];
            uint8_t p = (uint8_t)(p0 | p1 | p2);
            if (S2636_IS_PIXEL_DRAWN(p)) {
                g_scr_pen[y][x] = (uint8_t)(8u | S2636_PIXEL_COLOR(p));

                int d0 = S2636_IS_PIXEL_DRAWN(p0);
                int d1 = S2636_IS_PIXEL_DRAWN(p1);
                int d2 = S2636_IS_PIXEL_DRAWN(p2);
                if (d0 && d1) hw->collision |= 0x01u;
                if (d1 && d2) hw->collision |= 0x02u;
                if (d0 && d2) hw->collision |= 0x04u;

                if (g_scol_bg[y][x]) {
                    if (d0) hw->collision |= 0x10u;
                    if (d1) hw->collision |= 0x20u;
                    if (d2) hw->collision |= 0x40u;
                }
            }
        }
    }

    /* 6. Optional starfield */
    if (hw->stars_on) {
        for (uint16_t i = 0; i < g_total_stars; i++) {
            uint8_t sx = (uint8_t)(((g_stars[i].x + hw->stars_scroll) >> 1) % 240u);
            uint8_t sy = (uint8_t)g_stars[i].y;
            if (((sy >> 4) ^ (sx >> 5)) & 1u) {
                if (sy >= 8u && g_scr_pen[sy][sx] == 0u) {
                    g_scr_pen[sy][sx] = 7u;
                }
            }
        }
    }

    /* 7. Rotate ROT90 clockwise into 248x240 framebuffer (BGRA 0xFFRRGGBB) */
    for (int y = 8; y < 256; y++) {
        int dx = 255 - y; /* 0..247 */
        for (int x = 0; x < 240; x++) {
            int dy = x; /* 0..239 */
            g_fb[dy * HUNCHBAK_FB_W + dx] = g_palette[g_scr_pen[y][x] & 0x0Fu];
        }
    }
}

const uint32_t *hunchbak_video_framebuffer(void) {
    return g_fb;
}

int hunchbak_video_save_ppm(const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", HUNCHBAK_FB_W, HUNCHBAK_FB_H);
    for (int i = 0; i < HUNCHBAK_FB_W * HUNCHBAK_FB_H; i++) {
        uint32_t c = g_fb[i];
        uint8_t rgb[3] = {
            (uint8_t)((c >> 16) & 0xFFu),
            (uint8_t)((c >> 8) & 0xFFu),
            (uint8_t)(c & 0xFFu)
        };
        fwrite(rgb, 1, 3, fp);
    }
    fclose(fp);
    return 1;
}

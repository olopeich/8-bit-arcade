#include "video.h"

#include <stdio.h>
#include <string.h>

/* Clean-room Moon Cresta video renderer (BSD-3-Clause).
 * Matches MAME src/mame/galaxian/galaxian_v.cpp:
 *   - 32-color resistor-weighted PROM palette (l06_prom.bin)
 *   - 17-bit LFSR starfield (period = 131071) with per-frame scroll
 *   - 32x32 column-scrolled tilemap (0x9000..0x93FF + 0x9800..0x983F) with gfxbank[0..2]
 *   - 7 white shells + 1 yellow missile (0x9860..0x987F, 4 px each)
 *   - 8 x 16x16 sprites (0x9840..0x985F, offs < 12 -> sy++) with gfxbank[0..2]
 *   - ROT90 -> 224x256 (dx = 239 - gy, dy = gx)
 */

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open ROM: %s\n", path);
        return 0;
    }
    size_t got = fread(dst, 1, size, fp);
    fclose(fp);
    if (got != size) {
        fprintf(stderr, "[ERROR] Unexpected size in %s: %zu != %zu\n", path, got, size);
        return 0;
    }
    return 1;
}

static inline void plot_native(MooncrstVideo *v, int gx, int gy, uint32_t argb) {
    if (gx < 0 || gx > 255 || gy < 16 || gy > 239) {
        return;
    }
    int dx = 239 - gy;
    int dy = gx;
    v->fb[dy * MOONCRST_FB_W + dx] = argb;
}

static void init_stars_and_palette(MooncrstVideo *v) {
    /* Palette PROM (3R / 3G / 2B, exact resistor-weighted look matching Galaxian/Moon Cresta) */
    for (int i = 0; i < 32; i++) {
        uint8_t val = v->prom[i];
        uint32_t r = 0x21u * (val & 1u) + 0x47u * ((val >> 1) & 1u) + 0x97u * ((val >> 2) & 1u);
        uint32_t g = 0x21u * ((val >> 3) & 1u) + 0x47u * ((val >> 4) & 1u) + 0x97u * ((val >> 5) & 1u);
        uint32_t b = 0x52u * ((val >> 6) & 1u) + 0xADu * ((val >> 7) & 1u);
        v->palette[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }

    /* 64-entry starfield RGB LUT (2 bits per channel) */
    static const uint32_t k_star_map[4] = { 0x00u, 0x66u, 0x99u, 0xFFu };
    for (int i = 0; i < 64; i++) {
        uint32_t r = k_star_map[i & 3];
        uint32_t g = k_star_map[(i >> 2) & 3];
        uint32_t b = k_star_map[(i >> 4) & 3];
        v->star_color[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }

    /* Precalculate 17-bit LFSR star table (exact MAME galaxian_v.cpp:797-809) */
    uint32_t sr = 0u;
    for (uint32_t i = 0; i < MOONCRST_STAR_PERIOD; i++) {
        uint8_t en  = ((sr & 0x1FE01u) == 0x1FE00u) ? 0x80u : 0x00u;
        uint8_t col = (uint8_t)((~sr & 0x1F8u) >> 3);
        v->stars[i] = (uint8_t)(en | col);
        sr = (sr >> 1) | ((((sr >> 12) ^ ~sr) & 1u) << 16);
    }
    v->star_origin = 0u;
}

int mooncrst_video_load_roms(MooncrstVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    if (!load_exact(rom_dir, "mcs_b", &v->gfx1[0x0000u], 0x0800u)) return 0;
    if (!load_exact(rom_dir, "mcs_d", &v->gfx1[0x0800u], 0x0800u)) return 0;
    if (!load_exact(rom_dir, "mcs_a", &v->gfx1[0x1000u], 0x0800u)) return 0;
    if (!load_exact(rom_dir, "mcs_c", &v->gfx1[0x1800u], 0x0800u)) return 0;
    if (!load_exact(rom_dir, "l06_prom.bin", v->prom, sizeof(v->prom))) return 0;
    init_stars_and_palette(v);
    return 1;
}

void mooncrst_video_reset(MooncrstVideo *v) {
    v->star_origin = 0u;
    memset(v->fb, 0, sizeof(v->fb));
}

void mooncrst_video_advance_stars(MooncrstVideo *v, uint8_t flip_x) {
    if (flip_x) {
        v->star_origin = (v->star_origin + 1u) % MOONCRST_STAR_PERIOD;
    } else {
        v->star_origin = (v->star_origin + MOONCRST_STAR_PERIOD - 1u) % MOONCRST_STAR_PERIOD;
    }
}

void mooncrst_video_render(MooncrstVideo *v, const uint8_t *mem,
                           const uint8_t gfxbank[3],
                           uint8_t stars_en, uint8_t flip_x, uint8_t flip_y) {
    for (int i = 0; i < MOONCRST_FB_W * MOONCRST_FB_H; i++) {
        v->fb[i] = 0xFF000000u;
    }

    /* 1. 17-bit LFSR starfield */
    if (stars_en) {
        for (int gy = 16; gy <= 239; gy++) {
            uint32_t offs = (v->star_origin + (uint32_t)gy * 512u) % MOONCRST_STAR_PERIOD;
            for (int gx = 0; gx < 256; gx++) {
                int en_cell = (gy ^ (gx >> 3)) & 1;
                uint8_t st0 = v->stars[offs];
                if (++offs >= MOONCRST_STAR_PERIOD) offs = 0u;
                uint8_t st1 = v->stars[offs];
                if (++offs >= MOONCRST_STAR_PERIOD) offs = 0u;

                if (en_cell) {
                    if (st0 & 0x80u) {
                        plot_native(v, gx, gy, v->star_color[st0 & 0x3Fu]);
                    } else if (st1 & 0x80u) {
                        plot_native(v, gx, gy, v->star_color[st1 & 0x3Fu]);
                    }
                }
            }
        }
    }

    const uint8_t *plane0 = &v->gfx1[0x0000]; /* mcs_b + mcs_d (MSB bit 1) */
    const uint8_t *plane1 = &v->gfx1[0x1000]; /* mcs_a + mcs_c (LSB bit 0) */
    const uint8_t *vram   = &mem[0x9000];
    const uint8_t *attr   = &mem[0x9800];
    int fx_on = flip_x ? 1 : 0;
    int fy_on = flip_y ? 1 : 0;

    /* 2. 32x32 column-scrolled tilemap (pen 0 transparent) with Moon Cresta gfxbank */
    for (int row = 0; row < 32; row++) {
        for (int col = 0; col < 32; col++) {
            uint32_t code    = vram[row * 32 + col];
            if (gfxbank[2] && (code & 0xC0u) == 0x80u) {
                code = (code & 0x3Fu) | ((uint32_t)(gfxbank[0] & 1u) << 6) |
                       ((uint32_t)(gfxbank[1] & 1u) << 7) | 0x100u;
            }
            uint8_t scroll_y = attr[(col << 1)];
            uint8_t color    = attr[(col << 1) | 1] & 0x07u;
            uint32_t cbase   = (uint32_t)color << 2;
            uint32_t tbase   = code * 8u;

            for (int py = 0; py < 8; py++) {
                uint8_t b0 = plane0[tbase + (uint32_t)py];
                uint8_t b1 = plane1[tbase + (uint32_t)py];
                if ((b0 | b1) == 0u) continue;
                int gy = (row * 8 + py - (int)scroll_y) & 0xFF;
                if (fy_on) gy = 255 - gy;
                if (gy < 16 || gy > 239) continue;
                for (int px = 0; px < 8; px++) {
                    int bit = 7 - px;
                    uint8_t pen = (uint8_t)((((b0 >> bit) & 1u) << 1) | ((b1 >> bit) & 1u));
                    if (pen == 0u) continue;
                    int gx = col * 8 + px;
                    if (fx_on) gx = 255 - gx;
                    plot_native(v, gx, gy, v->palette[cbase + pen]);
                }
            }
        }
    }

    /* 3. Shells (0..6, white) & Missile (7, yellow) at 0x9860..0x987F (4 px horizontal) */
    const uint8_t *bullets = &mem[0x9860];
    for (int offs = 0; offs < 0x20; offs += 4) {
        int sy = 255 - (int)bullets[offs + 1];
        int sx = 255 - (int)bullets[offs + 3];
        if (fy_on) sy = 255 - sy;
        uint32_t col = (offs == 7 * 4) ? 0xFFEFEF00u : 0xFFEFEFEFu;
        for (int i = 0; i < 4; i++) {
            sx--;
            plot_native(v, sx, sy, col);
        }
    }

    /* 4. 8 x 16x16 sprites at 0x9840..0x985F (back-to-front, offs < 12 -> sy++) */
    const uint8_t *spr = &mem[0x9840];
    int clip_x0 = fx_on ? 0 : 1;
    int clip_x1 = fx_on ? 254 : 255;

    for (int offs = 0x1C; offs >= 0; offs -= 4) {
        int sx     = (int)spr[offs + 3] + 1;
        int sy     = (int)spr[offs];
        int sflipx = (spr[offs + 1] & 0x40u) ? 1 : 0;
        int sflipy = (spr[offs + 1] & 0x80u) ? 1 : 0;
        uint32_t code  = spr[offs + 1] & 0x3Fu;
        if (gfxbank[2] && (code & 0x30u) == 0x20u) {
            code = (code & 0x0Fu) | ((uint32_t)(gfxbank[0] & 1u) << 4) |
                   ((uint32_t)(gfxbank[1] & 1u) << 5) | 0x40u;
        }
        uint32_t color = spr[offs + 2] & 0x07u;
        uint32_t cbase = color << 2;

        if (fx_on) {
            sx = 240 - sx;
            sflipx = !sflipx;
        }
        if (fy_on) {
            sflipy = !sflipy;
        } else {
            sy = 240 - sy;
        }
        if (offs < 12) {
            sy++;
        }

        uint32_t sbase = code * 32u;
        for (int py = 0; py < 16; py++) {
            int gy = sy + py;
            if (gy < 16 || gy > 239) continue;
            int src_y = sflipy ? (15 - py) : py;
            int y_off = ((src_y & 8) ? 16 : 0) + (src_y & 7);

            for (int px = 0; px < 16; px++) {
                int gx = sx + px;
                if (gx < clip_x0 || gx > clip_x1) continue;
                int src_x = sflipx ? (15 - px) : px;
                uint32_t addr = sbase + (uint32_t)(((src_x & 8) ? 8 : 0) + y_off);
                int bit = 7 - (src_x & 7);
                uint8_t pen = (uint8_t)((((plane0[addr] >> bit) & 1u) << 1) |
                                        ((plane1[addr] >> bit) & 1u));
                if (pen == 0u) continue;
                plot_native(v, gx, gy, v->palette[cbase + pen]);
            }
        }
    }
}

const uint32_t *mooncrst_video_framebuffer(const MooncrstVideo *v) {
    return v->fb;
}

int mooncrst_video_save_ppm(const MooncrstVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", MOONCRST_FB_W, MOONCRST_FB_H);
    uint8_t row[MOONCRST_FB_W * 3];
    for (int y = 0; y < MOONCRST_FB_H; y++) {
        for (int x = 0; x < MOONCRST_FB_W; x++) {
            uint32_t p = v->fb[y * MOONCRST_FB_W + x];
            row[x * 3 + 0] = (uint8_t)((p >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((p >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(p & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

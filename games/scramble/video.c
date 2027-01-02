#include "video.h"

#include <stdio.h>
#include <string.h>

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

static inline void plot_native(ScrambleVideo *v, int gx, int gy, uint32_t argb) {
    if (gx < 0 || gx > 255 || gy < 16 || gy > 239) {
        return;
    }
    int dx = 239 - gy;
    int dy = gx;
    v->fb[dy * SCRAMBLE_FB_W + dx] = argb;
}

int scramble_video_load_roms(ScrambleVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    if (!load_exact(rom_dir, "c2.5f",   &v->gfx1[0x0000], 0x0800)) return 0;
    if (!load_exact(rom_dir, "c1.5h",   &v->gfx1[0x0800], 0x0800)) return 0;
    if (!load_exact(rom_dir, "c01s.6e", v->prom, sizeof(v->prom))) return 0;

    /* Exact Konami resistor-weighted palette PROM (3R / 3G / 2B) */
    for (int i = 0; i < 32; i++) {
        uint8_t val = v->prom[i];
        uint32_t r = 0x1Du * (val & 1u) + 0x3Eu * ((val >> 1) & 1u) + 0x85u * ((val >> 2) & 1u);
        uint32_t g = 0x1Du * ((val >> 3) & 1u) + 0x3Eu * ((val >> 4) & 1u) + 0x85u * ((val >> 5) & 1u);
        uint32_t b = 0x45u * ((val >> 6) & 1u) + 0x94u * ((val >> 7) & 1u);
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

    /* Precalculate 17-bit LFSR star table (MAME galaxian_v.cpp:789-812) */
    uint32_t sr = 0u;
    for (uint32_t i = 0; i < SCRAMBLE_STAR_PERIOD; i++) {
        uint8_t en  = ((sr & 0x1FE01u) == 0x1FE00u) ? 0x80u : 0x00u;
        uint8_t col = (uint8_t)((~sr & 0x1F8u) >> 3);
        v->stars[i] = (uint8_t)(en | col);
        sr = (sr >> 1) | ((((sr >> 12) ^ ~sr) & 1u) << 16);
    }
    v->star_origin = 0u;
    return 1;
}

void scramble_video_reset(ScrambleVideo *v) {
    v->star_origin = 0u;
    memset(v->fb, 0, sizeof(v->fb));
}

void scramble_video_advance_stars(ScrambleVideo *v, uint8_t flip_x) {
    if (flip_x) {
        v->star_origin = (v->star_origin + 1u) % SCRAMBLE_STAR_PERIOD;
    } else {
        v->star_origin = (v->star_origin + SCRAMBLE_STAR_PERIOD - 1u) % SCRAMBLE_STAR_PERIOD;
    }
}

void scramble_video_render_frame(ScrambleVideo *v, const Z80CPU *cpu, const ScrambleHW *hw) {
    /* scramble_draw_background (MAME galaxian_v.cpp:1032) */
    uint32_t bg = hw->bg_enable ? 0xFF000056u : 0xFF000000u;
    for (int i = 0; i < SCRAMBLE_FB_W * SCRAMBLE_FB_H; i++) {
        v->fb[i] = bg;
    }

    /* 17-bit LFSR starfield up to maxx = 232 (no stars in status bar) */
    if (hw->stars_enable) {
        for (int gy = 16; gy <= 239; gy++) {
            uint32_t offs = (v->star_origin + (uint32_t)gy * 512u) % SCRAMBLE_STAR_PERIOD;
            for (int gx = 0; gx < 232; gx++) {
                int en_cell = (gy ^ (gx >> 3)) & 1;
                uint8_t st0 = v->stars[offs];
                if (++offs >= SCRAMBLE_STAR_PERIOD) offs = 0u;
                uint8_t st1 = v->stars[offs];
                if (++offs >= SCRAMBLE_STAR_PERIOD) offs = 0u;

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

    const uint8_t *plane0 = &v->gfx1[0x0000]; /* c2.5f */
    const uint8_t *plane1 = &v->gfx1[0x0800]; /* c1.5h */
    const uint8_t *vram   = &cpu->mem[0x4800];
    const uint8_t *attr   = &cpu->mem[0x5000];
    const int fx_on = hw->flip_x ? 1 : 0;
    const int fy_on = hw->flip_y ? 1 : 0;

    /* Layer 1: 32x32 column-scrolled tilemap (pen 0 transparent) */
    for (int row = 0; row < 32; row++) {
        for (int col = 0; col < 32; col++) {
            uint8_t code     = vram[row * 32 + col];
            uint8_t scroll_y = attr[col << 1];
            uint8_t color    = attr[(col << 1) | 1] & 0x07u;
            uint32_t cbase   = (uint32_t)color << 2;
            uint32_t tbase   = (uint32_t)code * 8u;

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

    /* Layer 2: scramble_draw_bullet (0x5060..0x507F, yellow 2 px shells) */
    const uint8_t *bullets = &cpu->mem[0x5060];
    for (int offs = 0; offs < 0x20; offs += 4) {
        int sy = 255 - (int)bullets[offs + 1];
        int sx = 255 - (int)bullets[offs + 3] - 4;
        if (fy_on) sy = 255 - sy;
        for (int i = 0; i < 2; i++) {
            sx--;
            plot_native(v, sx, sy, 0xFFFFFF00u);
        }
    }

    /* Layer 3: 8 x 16x16 sprites at 0x5040..0x505F (back-to-front, offs < 12 -> sy++) */
    const uint8_t *spr = &cpu->mem[0x5040];
    int clip_x0 = fx_on ? 0 : 1;
    int clip_x1 = fx_on ? 254 : 255;

    for (int offs = 0x1C; offs >= 0; offs -= 4) {
        int sx     = (int)spr[offs + 3] + 1;
        int sy     = (int)spr[offs];
        int sflipx = (spr[offs + 1] & 0x40u) ? 1 : 0;
        int sflipy = (spr[offs + 1] & 0x80u) ? 1 : 0;
        uint32_t code  = spr[offs + 1] & 0x3Fu;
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

int scramble_video_save_ppm(const ScrambleVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return 0;
    fprintf(fp, "P6\n%d %d\n255\n", SCRAMBLE_FB_W, SCRAMBLE_FB_H);
    uint8_t row[SCRAMBLE_FB_W * 3];
    for (int y = 0; y < SCRAMBLE_FB_H; y++) {
        for (int x = 0; x < SCRAMBLE_FB_W; x++) {
            uint32_t p = v->fb[y * SCRAMBLE_FB_W + x];
            row[x * 3 + 0] = (uint8_t)((p >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((p >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(p & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

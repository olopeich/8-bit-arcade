#include "video.h"

#include <stdio.h>
#include <string.h>

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open video ROM: %s\n", path);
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

static void compute_weights(int count, const int *r, double pulldown, double *w) {
    double g_sum = (pulldown > 0.0) ? (1.0 / pulldown) : 0.0;
    for (int i = 0; i < count; i++) {
        g_sum += 1.0 / (double)r[i];
    }
    double max_v = 0.0;
    for (int i = 0; i < count; i++) {
        w[i] = (1.0 / (double)r[i]) / g_sum;
        max_v += w[i];
    }
    double scale = (max_v > 0.0) ? (255.0 / max_v) : 0.0;
    for (int i = 0; i < count; i++) {
        w[i] *= scale;
    }
}

static int combine_res_weights(int count, const double *w, uint8_t bits) {
    double sum = 0.0;
    for (int i = 0; i < count; i++) {
        if ((bits >> i) & 1u) {
            sum += w[i];
        }
    }
    int v = (int)(sum + 0.5);
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    return v;
}

static void build_palette(RallyxVideo *v, const uint8_t *pal_prom, const uint8_t *lut_prom) {
    /* MAME rallyx_v.cpp:61-112:
     *   R/G: {1000, 470, 220}, no pulldown
     *   B:   {470, 220}, 1000 ohm pulldown
     */
    static const int res_rg[3] = { 1000, 470, 220 };
    static const int res_b[2]  = { 470, 220 };
    double w_rg[3], w_b[2];
    compute_weights(3, res_rg, 0.0, w_rg);
    compute_weights(2, res_b, 1000.0, w_b);

    for (int i = 0; i < 32; i++) {
        uint8_t b = pal_prom[i];
        int r  = combine_res_weights(3, w_rg, (uint8_t)(b & 0x07u));
        int g  = combine_res_weights(3, w_rg, (uint8_t)((b >> 3) & 0x07u));
        int bl = combine_res_weights(2, w_b,  (uint8_t)((b >> 6) & 0x03u));
        v->palette[i] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
    }

    for (int i = 0; i < 256; i++) {
        v->color_lut[i] = (uint8_t)(lut_prom[i] & 0x0Fu);
    }
}

static void decode_gfx(RallyxVideo *v, const uint8_t *gfx1, const uint8_t *gfx2) {
    /* rallyx_charlayout: 256 8x8 2-bpp tiles (rallyx.cpp:715-724) */
    for (int t = 0; t < 256; t++) {
        const uint8_t *src = &gfx1[t * 16];
        for (int y = 0; y < 8; y++) {
            for (int x = 0; x < 8; x++) {
                uint8_t byte = src[(x < 4 ? 8 : 0) + y];
                uint8_t p0 = (uint8_t)((byte >> (7 - (x & 3))) & 1u);
                uint8_t p1 = (uint8_t)((byte >> (3 - (x & 3))) & 1u);
                v->tiles[t][y][x] = (uint8_t)((p0 << 1) | p1);
            }
        }
    }

    /* rallyx_spritelayout: 64 16x16 2-bpp sprites (rallyx.cpp:737-748) */
    static const int x_byte[16] = {
         8,  8,  8,  8,
        16, 16, 16, 16,
        24, 24, 24, 24,
         0,  0,  0,  0
    };
    static const int y_byte[16] = {
         0,  1,  2,  3,  4,  5,  6,  7,
        32, 33, 34, 35, 36, 37, 38, 39
    };
    for (int s = 0; s < 64; s++) {
        const uint8_t *src = &gfx1[s * 64];
        for (int y = 0; y < 16; y++) {
            int yo = y_byte[y];
            for (int x = 0; x < 16; x++) {
                uint8_t byte = src[x_byte[x] + yo];
                uint8_t p0 = (uint8_t)((byte >> (7 - (x & 3))) & 1u);
                uint8_t p1 = (uint8_t)((byte >> (3 - (x & 3))) & 1u);
                v->sprites[s][y][x] = (uint8_t)((p0 << 1) | p1);
            }
        }
    }

    /* dotlayout: 8 4x4 2-bpp radar dots (rallyx.cpp:763-772) */
    for (int s = 0; s < 8; s++) {
        for (int y = 0; y < 4; y++) {
            for (int x = 0; x < 4; x++) {
                v->dots[s][y][x] = (uint8_t)(gfx2[s * 16 + y * 4 + x] & 0x03u);
            }
        }
    }
}

int rallyx_video_load_roms(RallyxVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    uint8_t gfx1[0x1000];
    uint8_t gfx2[0x0100];
    uint8_t pal_prom[0x0020];
    uint8_t lut_prom[0x0100];

    if (!load_exact(rom_dir, "8e",          gfx1,     sizeof(gfx1)) ||
        !load_exact(rom_dir, "im5623.8m",   gfx2,     sizeof(gfx2)) ||
        !load_exact(rom_dir, "m3-7603.11n", pal_prom, sizeof(pal_prom)) ||
        !load_exact(rom_dir, "im5623.8p",   lut_prom, sizeof(lut_prom))) {
        return 0;
    }

    decode_gfx(v, gfx1, gfx2);
    build_palette(v, pal_prom, lut_prom);
    return 1;
}

static void draw_bullets(RallyxVideo *v, const uint8_t *vram, const RallyxHW *hw, int pass1) {
    int flip = hw->state.flip_screen & 1;
    for (int offs = 0x14; offs < 0x20; offs++) {
        int attr  = hw->state.radarattr[offs & 0x0F];
        int x     = (int)vram[0x20 + offs] + ((~attr & 0x01) << 8) - (flip ? 3 : 0);
        int y     = 253 - (int)vram[0x820 + offs];
        int shape = ((attr & 0x0E) >> 1) ^ 0x07;

        for (int py = 0; py < 4; py++) {
            int dy = y + py;
            if (dy < 16 || dy >= 240) {
                continue;
            }
            int row_off = (dy - 16) * RALLYX_FB_W;
            for (int px = 0; px < 4; px++) {
                int dx = x + px;
                if (dx < 0 || dx >= RALLYX_FB_W) {
                    continue;
                }
                uint8_t pen = v->dots[shape][py][px];
                if (pen == 3u) {
                    continue;
                }
                int p = row_off + dx;
                if (pass1) {
                    v->idx_fb[p] = (uint8_t)(0x10u | pen);
                } else {
                    uint8_t cur = v->idx_fb[p];
                    if (cur < 16u) {
                        v->idx_fb[p] = (uint8_t)(cur + 16u);
                    }
                }
            }
        }
    }
}

void rallyx_video_render(RallyxVideo *v, const uint8_t *mem, const RallyxHW *hw) {
    const uint8_t *vram = &mem[0x8000];
    int flip    = hw->state.flip_screen & 1;
    int bg_minx = flip ? 64  : 0;
    int bg_maxx = flip ? 287 : 223;
    int fg_minx = flip ? 0   : 224;
    int fg_maxx = flip ? 63  : 287;

    memset(v->prio_fb, 0, sizeof(v->prio_fb));

    /* 1. Background scrolling playfield (ram_offs = 0x400, 32x32, 256x256) */
    for (int y = 16; y < 240; y++) {
        int ty = flip ? ((255 - y + hw->state.scrolly) & 255)
                      : ((y + hw->state.scrolly) & 255);
        int trow_base = (ty >> 3) << 5;
        int py_raw = ty & 7;
        int dst_row = (y - 16) * RALLYX_FB_W;

        for (int x = bg_minx; x <= bg_maxx; x++) {
            int tx = flip ? ((287 - x + hw->state.scrollx + 3) & 255)
                          : ((x + hw->state.scrollx + 3) & 255);
            int idx   = trow_base + (tx >> 3);
            uint8_t code  = vram[0x400 + idx];
            uint8_t attr  = vram[0xC00 + idx];
            int color = attr & 0x3F;
            int cat   = (attr & 0x20u) ? 1 : 0;
            int fx    = (attr & 0x40u) == 0u; /* TILE_FLIPYX ^ TILE_FLIPX */
            int fy    = (attr & 0x80u) != 0u;
            int px    = fx ? (7 - (tx & 7)) : (tx & 7);
            int py    = fy ? (7 - py_raw)   : py_raw;
            uint8_t pen = v->tiles[code][py][px];
            v->idx_fb[dst_row + x]  = v->color_lut[(color << 2) | pen];
            v->prio_fb[dst_row + x] = (uint8_t)cat;
        }
    }

    /* 2. Foreground radar/score panel (ram_offs = 0x000, 8x32, 64x256) */
    for (int y = 16; y < 240; y++) {
        int ty = flip ? ((255 - y) & 255) : (y & 255);
        int trow_base = (ty >> 3) << 5;
        int py_raw = ty & 7;
        int dst_row = (y - 16) * RALLYX_FB_W;

        for (int x = fg_minx; x <= fg_maxx; x++) {
            int tx = flip ? ((63 - (x & 63)) & 63) : (x & 63);
            int idx   = (tx >> 3) + trow_base;
            uint8_t code  = vram[idx];
            uint8_t attr  = vram[0x800 + idx];
            int color = attr & 0x3F;
            int cat   = (attr & 0x20u) ? 1 : 0;
            int fx    = (attr & 0x40u) == 0u;
            int fy    = (attr & 0x80u) != 0u;
            int px    = fx ? (7 - (tx & 7)) : (tx & 7);
            int py    = fy ? (7 - py_raw)   : py_raw;
            uint8_t pen = v->tiles[code][py][px];
            v->idx_fb[dst_row + x]  = v->color_lut[(color << 2) | pen];
            v->prio_fb[dst_row + x] = (uint8_t)cat;
        }
    }

    /* 3. Bullets / radar dots pass 1 (normal palette bank 0x10..0x13) */
    draw_bullets(v, vram, hw, 1);

    /* 4. Sprites (offs = 0x1E down to 0x14, behind category-1 tiles) */
    for (int offs = 0x1E; offs >= 0x14; offs -= 2) {
        int sx    = (int)vram[offs + 1] + (((int)vram[0x800 + offs + 1] & 0x80) << 1);
        int sy    = 241 - (int)vram[0x800 + offs];
        int code  = (vram[offs] & 0xFCu) >> 2;
        int color = vram[0x800 + offs + 1] & 0x3F;
        int fx    = (vram[offs] & 1u) != 0u;
        int fy    = (vram[offs] & 2u) != 0u;

        for (int py = 0; py < 16; py++) {
            int dy = sy + py;
            if (dy < 16 || dy >= 240) {
                continue;
            }
            int row_off = (dy - 16) * RALLYX_FB_W;
            const uint8_t *srow = v->sprites[code][fy ? (15 - py) : py];
            for (int px = 0; px < 16; px++) {
                int dx = sx + px;
                if (dx < 0 || dx >= RALLYX_FB_W) {
                    continue;
                }
                int p = row_off + dx;
                if (v->prio_fb[p]) {
                    continue;
                }
                uint8_t pen = srow[fx ? (15 - px) : px];
                uint8_t cidx = v->color_lut[(color << 2) | pen];
                if (cidx != 0u) {
                    v->idx_fb[p] = cidx;
                }
            }
        }
    }

    /* 5. Bullets / radar dots pass 2 (shadow bank shift on sprites) */
    draw_bullets(v, vram, hw, 0);

    /* 6. Convert indirect palette indices -> ARGB framebuffer */
    for (int i = 0; i < RALLYX_FB_W * RALLYX_FB_H; i++) {
        v->fb[i] = v->palette[v->idx_fb[i] & 0x1Fu];
    }
}

int rallyx_video_save_ppm(const RallyxVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }

    fprintf(fp, "P6\n%d %d\n255\n", RALLYX_FB_W, RALLYX_FB_H);
    uint8_t row_rgb[RALLYX_FB_W * 3];
    for (int y = 0; y < RALLYX_FB_H; y++) {
        const uint32_t *src = &v->fb[y * RALLYX_FB_W];
        for (int x = 0; x < RALLYX_FB_W; x++) {
            uint32_t p = src[x];
            row_rgb[x * 3 + 0] = (uint8_t)((p >> 16) & 0xFFu);
            row_rgb[x * 3 + 1] = (uint8_t)((p >> 8) & 0xFFu);
            row_rgb[x * 3 + 2] = (uint8_t)(p & 0xFFu);
        }
        fwrite(row_rgb, 1, sizeof(row_rgb), fp);
    }

    fclose(fp);
    return 1;
}

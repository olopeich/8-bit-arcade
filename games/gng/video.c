#include "video.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline uint8_t readbit(const uint8_t *src, uint32_t bitnum) {
    return (uint8_t)((src[bitnum >> 3] >> (7u - (bitnum & 7u))) & 1u);
}

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open GFX ROM: %s\n", path);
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

static void decode_chars(GngVideo *v, const uint8_t *src) {
    static const uint32_t planeoff[2] = { 4u, 0u };
    static const uint32_t xoff[8] = { 0u, 1u, 2u, 3u, 8u, 9u, 10u, 11u };

    for (uint32_t code = 0; code < 1024u; code++) {
        uint32_t base = code * (16u * 8u);
        for (uint32_t y = 0; y < 8u; y++) {
            uint32_t yoff = y * 16u;
            for (uint32_t x = 0; x < 8u; x++) {
                uint8_t p = 0u;
                for (uint32_t pl = 0; pl < 2u; pl++) {
                    if (readbit(src, base + planeoff[pl] + yoff + xoff[x])) {
                        p |= (uint8_t)(1u << (1u - pl));
                    }
                }
                v->chars[code][y][x] = p;
            }
        }
    }
}

static void decode_tiles(GngVideo *v, const uint8_t *src) {
    static const uint32_t planeoff[3] = { 0x10000u * 8u, 0x08000u * 8u, 0u };
    static const uint32_t xoff[16] = {
        0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u,
        128u, 129u, 130u, 131u, 132u, 133u, 134u, 135u
    };

    for (uint32_t code = 0; code < 1024u; code++) {
        uint32_t base = code * (32u * 8u);
        for (uint32_t y = 0; y < 16u; y++) {
            uint32_t yoff = y * 8u;
            for (uint32_t x = 0; x < 16u; x++) {
                uint8_t p = 0u;
                for (uint32_t pl = 0; pl < 3u; pl++) {
                    if (readbit(src, base + planeoff[pl] + yoff + xoff[x])) {
                        p |= (uint8_t)(1u << (2u - pl));
                    }
                }
                v->tiles[code][y][x] = p;
            }
        }
    }
}

static void decode_sprites(GngVideo *v, const uint8_t *src) {
    static const uint32_t planeoff[4] = {
        0x10000u * 8u + 4u, 0x10000u * 8u, 4u, 0u
    };
    static const uint32_t xoff[16] = {
        0u, 1u, 2u, 3u, 8u, 9u, 10u, 11u,
        256u, 257u, 258u, 259u, 264u, 265u, 266u, 267u
    };

    for (uint32_t code = 0; code < 1024u; code++) {
        uint32_t base = code * (64u * 8u);
        for (uint32_t y = 0; y < 16u; y++) {
            uint32_t yoff = y * 16u;
            for (uint32_t x = 0; x < 16u; x++) {
                uint8_t p = 0u;
                for (uint32_t pl = 0; pl < 4u; pl++) {
                    if (readbit(src, base + planeoff[pl] + yoff + xoff[x])) {
                        p |= (uint8_t)(1u << (3u - pl));
                    }
                }
                v->sprites[code][y][x] = p;
            }
        }
    }
}

int gng_video_load_roms(GngVideo *v, const char *rom_dir) {
    uint8_t *chars_raw   = (uint8_t *)malloc(0x04000);
    uint8_t *tiles_raw   = (uint8_t *)malloc(0x18000);
    uint8_t *sprites_raw = (uint8_t *)malloc(0x20000);
    if (!chars_raw || !tiles_raw || !sprites_raw) {
        free(chars_raw);
        free(tiles_raw);
        free(sprites_raw);
        return 0;
    }

    /* MAME gng.cpp:656: sprites region is ROMREGION_ERASEFF */
    memset(sprites_raw, 0xFF, 0x20000);

    int ok =
        load_exact(rom_dir, "gg1.bin",  chars_raw,            0x4000) &&
        load_exact(rom_dir, "gg11.bin", tiles_raw + 0x00000,  0x4000) &&
        load_exact(rom_dir, "gg10.bin", tiles_raw + 0x04000,  0x4000) &&
        load_exact(rom_dir, "gg9.bin",  tiles_raw + 0x08000,  0x4000) &&
        load_exact(rom_dir, "gg8.bin",  tiles_raw + 0x0C000,  0x4000) &&
        load_exact(rom_dir, "gg7.bin",  tiles_raw + 0x10000,  0x4000) &&
        load_exact(rom_dir, "gg6.bin",  tiles_raw + 0x14000,  0x4000) &&
        load_exact(rom_dir, "gg17.bin", sprites_raw + 0x00000, 0x4000) &&
        load_exact(rom_dir, "gg16.bin", sprites_raw + 0x04000, 0x4000) &&
        load_exact(rom_dir, "gg15.bin", sprites_raw + 0x08000, 0x4000) &&
        load_exact(rom_dir, "gg14.bin", sprites_raw + 0x10000, 0x4000) &&
        load_exact(rom_dir, "gg13.bin", sprites_raw + 0x14000, 0x4000) &&
        load_exact(rom_dir, "gg12.bin", sprites_raw + 0x18000, 0x4000);

    if (ok) {
        decode_chars(v, chars_raw);
        decode_tiles(v, tiles_raw);
        decode_sprites(v, sprites_raw);
    }

    free(chars_raw);
    free(tiles_raw);
    free(sprites_raw);
    return ok;
}

static void build_palette(GngVideo *v, const GngHW *hw) {
    /* MAME RGBx_444: entry = base | (ext << 8) => RRRRGGGG BBBBxxxx */
    for (int i = 0; i < 256; i++) {
        uint8_t ext  = hw->state.palette_ext[i];
        uint8_t base = hw->state.palette_base[i];
        uint32_t r = (uint32_t)((ext >> 4) & 0x0Fu) * 17u;
        uint32_t g = (uint32_t)(ext & 0x0Fu) * 17u;
        uint32_t b = (uint32_t)((base >> 4) & 0x0Fu) * 17u;
        v->palette[i] = (r << 16) | (g << 8) | b;
    }
}

static void draw_bg_layer(GngVideo *v, const uint8_t *bgvram, int scrollx, int scrolly,
                          int flip_screen, int front_layer) {
    for (int sy = 0; sy < GNG_FB_H; sy++) {
        int raw_y = sy + GNG_VIS_Y0;
        int wy = (flip_screen ? (255 - raw_y) : raw_y) + scrolly;
        wy &= 511;
        int tile_row = wy >> 4;
        int py_base  = wy & 15;
        uint32_t *dst = &v->fb[sy * GNG_FB_W];

        for (int sx = 0; sx < GNG_FB_W; sx++) {
            int wx = (flip_screen ? (255 - sx) : sx) + scrollx;
            wx &= 511;
            int tile_col = wx >> 4;
            int px_base  = wx & 15;

            /* TILEMAP_SCAN_COLS: col * 32 + row */
            int idx = (tile_col << 5) | tile_row;
            uint8_t ch   = bgvram[idx];
            uint8_t attr = bgvram[idx + 0x400];
            int code     = (int)ch + (((int)attr & 0xC0) << 2);
            int color    = (int)(attr & 0x07u);
            int group    = (int)((attr >> 3) & 1u);
            int flipx    = (attr & 0x10u) != 0u;
            int flipy    = (attr & 0x20u) != 0u;

            if (front_layer && group == 0) {
                continue;
            }

            int px = flipx ? (15 - px_base) : px_base;
            int py = flipy ? (15 - py_base) : py_base;
            uint8_t pen = v->tiles[code][py][px];

            if (!front_layer) {
                /* Back half (LAYER1): group 0 draws all pens; group 1 draws pens 0 and 6 */
                if (group == 0 || pen == 0u || pen == 6u) {
                    dst[sx] = v->palette[(color << 3) + pen];
                } else {
                    /* Ensure buffer behind transparent front pixels is defined */
                    dst[sx] = v->palette[(color << 3)];
                }
            } else {
                /* Front half (LAYER0): group 1 draws pens != 0 && != 6 */
                if (pen != 0u && pen != 6u) {
                    dst[sx] = v->palette[(color << 3) + pen];
                }
            }
        }
    }
}

static void draw_sprites(GngVideo *v, const uint8_t *spr, int flip_screen) {
    /* MAME gng.cpp:200-221: iterate backwards from 0x1FC to 0 */
    for (int offs = 0x1FC; offs >= 0; offs -= 4) {
        uint8_t attr = spr[offs + 1];
        int sx    = (int)spr[offs + 3] - 0x100 * (int)(attr & 1u);
        int sy    = (int)spr[offs + 2];
        int flipx = (attr & 0x04u) != 0u;
        int flipy = (attr & 0x08u) != 0u;
        int code  = (int)spr[offs] + (((int)attr << 2) & 0x300);
        int color = (int)((attr >> 4) & 3u);

        if (flip_screen) {
            sx = 240 - sx;
            sy = 240 - sy;
            flipx = !flipx;
            flipy = !flipy;
        }

        int pal_base = 0x40 + (color << 4);
        for (int py = 0; py < 16; py++) {
            int dy = sy + py - GNG_VIS_Y0;
            if (dy < 0 || dy >= GNG_FB_H) {
                continue;
            }
            int src_y = flipy ? (15 - py) : py;
            uint32_t *dst = &v->fb[dy * GNG_FB_W];
            for (int px = 0; px < 16; px++) {
                int dx = sx + px;
                if (dx < 0 || dx >= GNG_FB_W) {
                    continue;
                }
                int src_x = flipx ? (15 - px) : px;
                uint8_t pen = v->sprites[code][src_y][src_x];
                if (pen != 15u) {
                    dst[dx] = v->palette[pal_base + pen];
                }
            }
        }
    }
}

static void draw_fg_layer(GngVideo *v, const uint8_t *fgvram, int flip_screen) {
    for (int sy = 0; sy < GNG_FB_H; sy++) {
        int raw_y = sy + GNG_VIS_Y0;
        int fy = flip_screen ? (255 - raw_y) : raw_y;
        int tile_row = (fy >> 3) & 31;
        int py_base  = fy & 7;
        uint32_t *dst = &v->fb[sy * GNG_FB_W];

        for (int sx = 0; sx < GNG_FB_W; sx++) {
            int fx = flip_screen ? (255 - sx) : sx;
            int tile_col = (fx >> 3) & 31;
            int px_base  = fx & 7;

            /* TILEMAP_SCAN_ROWS: row * 32 + col */
            int idx = (tile_row << 5) | tile_col;
            uint8_t ch   = fgvram[idx];
            uint8_t attr = fgvram[idx + 0x400];
            int code     = (int)ch + (((int)attr & 0xC0) << 2);
            int color    = (int)(attr & 0x0Fu);
            int flipx    = (attr & 0x10u) != 0u;
            int flipy    = (attr & 0x20u) != 0u;

            int px = flipx ? (7 - px_base) : px_base;
            int py = flipy ? (7 - py_base) : py_base;
            uint8_t pen = v->chars[code][py][px];
            if (pen != 3u) {
                dst[sx] = v->palette[0x80 + (color << 2) + pen];
            }
        }
    }
}

void gng_video_render(GngVideo *v, const uint8_t *mem, const GngHW *hw) {
    build_palette(v, hw);
    int scrollx = (int)hw->state.scrollx[0] + 256 * (int)hw->state.scrollx[1];
    int scrolly = (int)hw->state.scrolly[0] + 256 * (int)hw->state.scrolly[1];
    int flip    = hw->state.flip_screen ? 1 : 0;

    /* Exact MAME gng.cpp:226-229 4-pass render order */
    draw_bg_layer(v, &mem[0x2800], scrollx, scrolly, flip, 0);
    draw_sprites(v, hw->state.spriteram_buf, flip);
    draw_bg_layer(v, &mem[0x2800], scrollx, scrolly, flip, 1);
    draw_fg_layer(v, &mem[0x2000], flip);
}

int gng_video_save_ppm(const GngVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Could not write PPM: %s\n", path);
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", GNG_FB_W, GNG_FB_H);
    uint8_t row[GNG_FB_W * 3];
    for (int y = 0; y < GNG_FB_H; y++) {
        const uint32_t *src = &v->fb[y * GNG_FB_W];
        for (int x = 0; x < GNG_FB_W; x++) {
            uint32_t px = src[x];
            row[x * 3 + 0] = (uint8_t)((px >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((px >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(px & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

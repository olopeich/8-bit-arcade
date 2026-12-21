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

static void decode_chars(XsleenaVideo *v, const uint8_t *src) {
    /* MAME xain.cpp:452-461 charlayout */
    static const uint32_t planeoff[4] = { 0u, 2u, 4u, 6u };
    static const uint32_t xoff[8] = {
        1u, 0u,
        65u, 64u,
        129u, 128u,
        193u, 192u
    };

    for (uint32_t code = 0; code < 1024u; code++) {
        uint32_t base = code * (32u * 8u);
        for (uint32_t y = 0; y < 8u; y++) {
            uint32_t yoff = y * 8u;
            for (uint32_t x = 0; x < 8u; x++) {
                uint8_t p = 0u;
                for (uint32_t pl = 0; pl < 4u; pl++) {
                    if (readbit(src, base + planeoff[pl] + yoff + xoff[x])) {
                        p |= (uint8_t)(1u << (3u - pl));
                    }
                }
                v->chars[code][y][x] = p;
            }
        }
    }
}

static void decode_tiles_4bpp(uint8_t dst[2048][16][16], const uint8_t *src) {
    /* MAME xain.cpp:463-472 tilelayout (region size 0x40000, half = 0x20000) */
    static const uint32_t planeoff[4] = {
        0x20000u * 8u + 0u,
        0x20000u * 8u + 4u,
        0u,
        4u
    };
    static const uint32_t xoff[16] = {
        3u, 2u, 1u, 0u,
        131u, 130u, 129u, 128u,
        259u, 258u, 257u, 256u,
        387u, 386u, 385u, 384u
    };

    for (uint32_t code = 0; code < 2048u; code++) {
        uint32_t base = code * (64u * 8u);
        for (uint32_t y = 0; y < 16u; y++) {
            uint32_t yoff = y * 8u;
            for (uint32_t x = 0; x < 16u; x++) {
                uint8_t p = 0u;
                for (uint32_t pl = 0; pl < 4u; pl++) {
                    if (readbit(src, base + planeoff[pl] + yoff + xoff[x])) {
                        p |= (uint8_t)(1u << (3u - pl));
                    }
                }
                dst[code][y][x] = p;
            }
        }
    }
}

int xsleena_video_load_roms(XsleenaVideo *v, const char *rom_dir) {
    uint8_t *gfx1 = (uint8_t *)calloc(1u, 0x08000u);
    uint8_t *gfx2 = (uint8_t *)calloc(1u, 0x40000u);
    uint8_t *gfx3 = (uint8_t *)calloc(1u, 0x40000u);
    uint8_t *gfx4 = (uint8_t *)calloc(1u, 0x40000u);
    if (!gfx1 || !gfx2 || !gfx3 || !gfx4) {
        free(gfx1); free(gfx2); free(gfx3); free(gfx4);
        return 0;
    }

    int ok =
        load_exact(rom_dir, "pb-0.ic24", gfx1, 0x8000u) &&

        load_exact(rom_dir, "pk-0.ic136", gfx2 + 0x00000u, 0x8000u) &&
        load_exact(rom_dir, "pl-0.ic135", gfx2 + 0x08000u, 0x8000u) &&
        load_exact(rom_dir, "pm-0.ic134", gfx2 + 0x10000u, 0x8000u) &&
        load_exact(rom_dir, "pn-0.ic133", gfx2 + 0x18000u, 0x8000u) &&
        load_exact(rom_dir, "pc-0.ic114", gfx2 + 0x20000u, 0x8000u) &&
        load_exact(rom_dir, "pd-0.ic113", gfx2 + 0x28000u, 0x8000u) &&
        load_exact(rom_dir, "pe-0.ic112", gfx2 + 0x30000u, 0x8000u) &&
        load_exact(rom_dir, "pf-0.ic111", gfx2 + 0x38000u, 0x8000u) &&

        load_exact(rom_dir, "p5-0.ic44",  gfx3 + 0x00000u, 0x8000u) &&
        load_exact(rom_dir, "p4-0.ic45",  gfx3 + 0x08000u, 0x8000u) &&
        load_exact(rom_dir, "p3-0.ic46",  gfx3 + 0x10000u, 0x8000u) &&
        /* 0x18000..0x1FFFF empty (zeroed) */
        load_exact(rom_dir, "p6-0.ic43",  gfx3 + 0x20000u, 0x8000u) &&
        load_exact(rom_dir, "p7-0.ic42",  gfx3 + 0x28000u, 0x8000u) &&
        load_exact(rom_dir, "p8-0.ic41",  gfx3 + 0x30000u, 0x8000u) &&
        /* 0x38000..0x3FFFF empty (zeroed) */

        load_exact(rom_dir, "po-0.ic131", gfx4 + 0x00000u, 0x8000u) &&
        load_exact(rom_dir, "pp-0.ic130", gfx4 + 0x08000u, 0x8000u) &&
        load_exact(rom_dir, "pq-0.ic129", gfx4 + 0x10000u, 0x8000u) &&
        load_exact(rom_dir, "pr-0.ic128", gfx4 + 0x18000u, 0x8000u) &&
        load_exact(rom_dir, "pg-0.ic109", gfx4 + 0x20000u, 0x8000u) &&
        load_exact(rom_dir, "ph-0.ic108", gfx4 + 0x28000u, 0x8000u) &&
        load_exact(rom_dir, "pi-0.ic107", gfx4 + 0x30000u, 0x8000u) &&
        load_exact(rom_dir, "pj-0.ic106", gfx4 + 0x38000u, 0x8000u);

    if (ok) {
        decode_chars(v, gfx1);
        decode_tiles_4bpp(v->bg1_tiles, gfx2);
        decode_tiles_4bpp(v->bg0_tiles, gfx3);
        decode_tiles_4bpp(v->sprites,   gfx4);
        memset(v->palette, 0, sizeof(v->palette));
        memset(v->fb, 0, sizeof(v->fb));
    }

    free(gfx1);
    free(gfx2);
    free(gfx3);
    free(gfx4);
    return ok;
}

void xsleena_video_update_palette(XsleenaVideo *v, uint16_t idx, uint8_t base, uint8_t ext) {
    /* MAME xBGR_444: raw = base | (ext << 8) => xxxxBBBB GGGGRRRR */
    if (idx < 512u) {
        uint32_t r = (uint32_t)(base & 0x0Fu) * 17u;
        uint32_t g = (uint32_t)((base >> 4) & 0x0Fu) * 17u;
        uint32_t b = (uint32_t)(ext & 0x0Fu) * 17u;
        v->palette[idx] = (r << 16) | (g << 8) | b;
    }
}

void xsleena_video_rebuild_palette(XsleenaVideo *v, const XsleenaHW *hw) {
    for (uint16_t i = 0; i < 512u; i++) {
        xsleena_video_update_palette(v, i, hw->state.palette_base[i], hw->state.palette_ext[i]);
    }
}

static void draw_bg_line(const XsleenaVideo *v, uint32_t *dst,
                         const uint8_t *bgram,
                         const uint8_t tiles[2048][16][16],
                         int pal_base, int scrollx, int scrolly,
                         int flip, int raw_y, int opaque) {
    int wy = ((flip ? (255 - raw_y) : raw_y) + scrolly) & 511;
    int tile_row = wy >> 4;
    int py_base  = wy & 15;
    int py       = flip ? (15 - py_base) : py_base;
    int row_part = ((tile_row & 0x0F) << 4) + ((tile_row & 0x10) << 5);

    for (int sx = 0; sx < XSLEENA_FB_W; sx++) {
        int wx = ((flip ? (255 - sx) : sx) + scrollx) & 511;
        int tile_col = wx >> 4;
        int px_base  = wx & 15;

        int idx = (tile_col & 0x0F) + ((tile_col & 0x10) << 4) + row_part;
        uint8_t attr = bgram[idx | 0x400];
        int code  = (int)bgram[idx] | (((int)attr & 7) << 8);
        int color = (int)((attr >> 4) & 7u);
        int flipx = ((attr & 0x80u) != 0u) ^ flip;
        int px    = flipx ? (15 - px_base) : px_base;

        uint8_t pen = tiles[code][py][px];
        if (opaque || pen != 0u) {
            dst[sx] = v->palette[pal_base + (color << 4) + pen];
        }
    }
}

static void draw_char_line(const XsleenaVideo *v, uint32_t *dst,
                           const uint8_t *charram, int flip, int raw_y, int opaque) {
    int fy       = flip ? (255 - raw_y) : raw_y;
    int tile_row = (fy >> 3) & 31;
    int py       = fy & 7;
    int row_base = tile_row << 5;

    for (int sx = 0; sx < XSLEENA_FB_W; sx++) {
        int fx       = flip ? (255 - sx) : sx;
        int tile_col = (fx >> 3) & 31;
        int px       = fx & 7;

        int idx = row_base | tile_col;
        uint8_t attr = charram[idx | 0x400];
        int code  = (int)charram[idx] | (((int)attr & 3) << 8);
        int color = (int)((attr >> 5) & 7u);

        uint8_t pen = v->chars[code][py][px];
        if (opaque || pen != 0u) {
            dst[sx] = v->palette[(color << 4) + pen];
        }
    }
}

static void draw_sprite_16x16_line(const XsleenaVideo *v, uint32_t *dst,
                                   int code, int color, int flipx, int flipy,
                                   int sx, int sy, int raw_y) {
    int py = raw_y - sy;
    if (py < 0 || py >= 16) {
        return;
    }
    int src_y = flipy ? (15 - py) : py;
    int pal_base = 128 + (color << 4);
    const uint8_t *row = v->sprites[code & 0x7FF][src_y];

    for (int px = 0; px < 16; px++) {
        int dx = sx + px;
        if (dx < 0 || dx >= XSLEENA_FB_W) {
            continue;
        }
        int src_x = flipx ? (15 - px) : px;
        uint8_t pen = row[src_x];
        if (pen != 0u) {
            dst[dx] = v->palette[pal_base + pen];
        }
    }
}

static void draw_sprites_line(const XsleenaVideo *v, uint32_t *dst,
                              const uint8_t *spr, int flip, int raw_y) {
    /* MAME xain_v.cpp:122-164: 96 entries (0x180 bytes), forward order */
    for (int offs = 0; offs < 0x180; offs += 4) {
        uint8_t attr = spr[offs + 1];
        int numtile = (int)spr[offs + 2] | (((int)attr & 7) << 8);
        int color   = (int)((attr & 0x38u) >> 3);

        int sx = 238 - (int)spr[offs + 3];
        if (sx <= -7) sx += 256;
        int sy = 240 - (int)spr[offs];
        if (sy <= -7) sy += 256;
        int flipx = (attr & 0x40u) != 0u;
        int flipy = 0;
        if (flip) {
            sx = 238 - sx;
            sy = 240 - sy;
            flipx = !flipx;
            flipy = !flipy;
        }

        if (attr & 0x80u) {
            draw_sprite_16x16_line(v, dst, numtile,     color, flipx, flipy,
                                   sx, flipy ? (sy + 16) : (sy - 16), raw_y);
            draw_sprite_16x16_line(v, dst, numtile + 1, color, flipx, flipy,
                                   sx, sy, raw_y);
        } else {
            draw_sprite_16x16_line(v, dst, numtile,     color, flipx, flipy,
                                   sx, sy, raw_y);
        }
    }
}

void xsleena_video_render_scanline(XsleenaVideo *v, const uint8_t *mem, const XsleenaHW *hw, int raw_y) {
    if (raw_y < XSLEENA_VIS_Y0 || raw_y >= XSLEENA_VIS_Y0 + XSLEENA_FB_H) {
        return;
    }
    uint32_t *dst = &v->fb[(raw_y - XSLEENA_VIS_Y0) * XSLEENA_FB_W];

    const uint8_t *charram = &mem[0x2000];
    const uint8_t *bgram1  = &mem[0x2800]; /* gfx2, pal base 256 */
    const uint8_t *bgram0  = &mem[0x3000]; /* gfx3, pal base 384 */
    const uint8_t *sprram  = &mem[0x3800];

    int scx0 = (int)hw->state.scrollx[0][0] | ((int)hw->state.scrollx[0][1] << 8);
    int scy0 = (int)hw->state.scrolly[0][0] | ((int)hw->state.scrolly[0][1] << 8);
    int scx1 = (int)hw->state.scrollx[1][0] | ((int)hw->state.scrollx[1][1] << 8);
    int scy1 = (int)hw->state.scrolly[1][0] | ((int)hw->state.scrolly[1][1] << 8);
    int flip = hw->state.flip_screen ? 1 : 0;

    switch (hw->state.pri & 7u) {
        case 0:
            draw_bg_line(v, dst, bgram0, v->bg0_tiles, 384, scx0, scy0, flip, raw_y, 1);
            draw_bg_line(v, dst, bgram1, v->bg1_tiles, 256, scx1, scy1, flip, raw_y, 0);
            draw_sprites_line(v, dst, sprram, flip, raw_y);
            draw_char_line(v, dst, charram, flip, raw_y, 0);
            break;
        case 1:
            draw_bg_line(v, dst, bgram1, v->bg1_tiles, 256, scx1, scy1, flip, raw_y, 1);
            draw_bg_line(v, dst, bgram0, v->bg0_tiles, 384, scx0, scy0, flip, raw_y, 0);
            draw_sprites_line(v, dst, sprram, flip, raw_y);
            draw_char_line(v, dst, charram, flip, raw_y, 0);
            break;
        case 2:
            draw_char_line(v, dst, charram, flip, raw_y, 1);
            draw_bg_line(v, dst, bgram0, v->bg0_tiles, 384, scx0, scy0, flip, raw_y, 0);
            draw_sprites_line(v, dst, sprram, flip, raw_y);
            draw_bg_line(v, dst, bgram1, v->bg1_tiles, 256, scx1, scy1, flip, raw_y, 0);
            break;
        case 3:
            draw_char_line(v, dst, charram, flip, raw_y, 1);
            draw_bg_line(v, dst, bgram1, v->bg1_tiles, 256, scx1, scy1, flip, raw_y, 0);
            draw_sprites_line(v, dst, sprram, flip, raw_y);
            draw_bg_line(v, dst, bgram0, v->bg0_tiles, 384, scx0, scy0, flip, raw_y, 0);
            break;
        case 4:
            draw_bg_line(v, dst, bgram0, v->bg0_tiles, 384, scx0, scy0, flip, raw_y, 1);
            draw_char_line(v, dst, charram, flip, raw_y, 0);
            draw_sprites_line(v, dst, sprram, flip, raw_y);
            draw_bg_line(v, dst, bgram1, v->bg1_tiles, 256, scx1, scy1, flip, raw_y, 0);
            break;
        case 5:
            draw_bg_line(v, dst, bgram1, v->bg1_tiles, 256, scx1, scy1, flip, raw_y, 1);
            draw_char_line(v, dst, charram, flip, raw_y, 0);
            draw_sprites_line(v, dst, sprram, flip, raw_y);
            draw_bg_line(v, dst, bgram0, v->bg0_tiles, 384, scx0, scy0, flip, raw_y, 0);
            break;
        case 6:
            draw_bg_line(v, dst, bgram0, v->bg0_tiles, 384, scx0, scy0, flip, raw_y, 1);
            draw_sprites_line(v, dst, sprram, flip, raw_y);
            draw_bg_line(v, dst, bgram1, v->bg1_tiles, 256, scx1, scy1, flip, raw_y, 0);
            draw_char_line(v, dst, charram, flip, raw_y, 0);
            break;
        case 7:
            draw_bg_line(v, dst, bgram1, v->bg1_tiles, 256, scx1, scy1, flip, raw_y, 1);
            draw_sprites_line(v, dst, sprram, flip, raw_y);
            draw_bg_line(v, dst, bgram0, v->bg0_tiles, 384, scx0, scy0, flip, raw_y, 0);
            draw_char_line(v, dst, charram, flip, raw_y, 0);
            break;
    }
}

void xsleena_video_render_full(XsleenaVideo *v, const uint8_t *mem, const XsleenaHW *hw) {
    for (int raw_y = XSLEENA_VIS_Y0; raw_y < XSLEENA_VIS_Y0 + XSLEENA_FB_H; raw_y++) {
        xsleena_video_render_scanline(v, mem, hw, raw_y);
    }
}

int xsleena_video_save_ppm(const XsleenaVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Could not write PPM: %s\n", path);
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", XSLEENA_FB_W, XSLEENA_FB_H);
    uint8_t row[XSLEENA_FB_W * 3];
    for (int y = 0; y < XSLEENA_FB_H; y++) {
        const uint32_t *src = &v->fb[y * XSLEENA_FB_W];
        for (int x = 0; x < XSLEENA_FB_W; x++) {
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

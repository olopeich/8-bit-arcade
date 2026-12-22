#include "video.h"
#include "hw.h"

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

static void decode_chars(DdragonVideo *v, const uint8_t *src) {
    /* MAME ddragon.cpp char_layout */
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

static void decode_tiles_4bpp(uint8_t (*dst)[16][16], uint32_t count,
                              const uint8_t *src, uint32_t region_size) {
    /* MAME ddragon.cpp tile_layout: planeoff = { RGN_FRAC(1,2)+0, RGN_FRAC(1,2)+4, 0, 4 } */
    uint32_t half_bits = (region_size >> 1) * 8u;
    const uint32_t planeoff[4] = {
        half_bits + 0u,
        half_bits + 4u,
        0u,
        4u
    };
    static const uint32_t xoff[16] = {
        3u, 2u, 1u, 0u,
        131u, 130u, 129u, 128u,
        259u, 258u, 257u, 256u,
        387u, 386u, 385u, 384u
    };

    for (uint32_t code = 0; code < count; code++) {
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

int ddragon_video_load_roms(DdragonVideo *v, const char *rom_dir) {
    uint8_t *chars   = (uint8_t *)calloc(1u, 0x08000u);
    uint8_t *tiles   = (uint8_t *)calloc(1u, 0x40000u);
    uint8_t *sprites = (uint8_t *)calloc(1u, 0x80000u);
    if (!chars || !tiles || !sprites) {
        free(chars);
        free(tiles);
        free(sprites);
        return 0;
    }

    int ok =
        load_exact(rom_dir, "21j-5", chars, 0x08000u) &&
        load_exact(rom_dir, "21j-8", tiles + 0x00000u, 0x10000u) &&
        load_exact(rom_dir, "21j-9", tiles + 0x10000u, 0x10000u) &&
        load_exact(rom_dir, "21j-i", tiles + 0x20000u, 0x10000u) &&
        load_exact(rom_dir, "21j-j", tiles + 0x30000u, 0x10000u) &&
        load_exact(rom_dir, "21j-a", sprites + 0x00000u, 0x10000u) &&
        load_exact(rom_dir, "21j-b", sprites + 0x10000u, 0x10000u) &&
        load_exact(rom_dir, "21j-c", sprites + 0x20000u, 0x10000u) &&
        load_exact(rom_dir, "21j-d", sprites + 0x30000u, 0x10000u) &&
        load_exact(rom_dir, "21j-e", sprites + 0x40000u, 0x10000u) &&
        load_exact(rom_dir, "21j-f", sprites + 0x50000u, 0x10000u) &&
        load_exact(rom_dir, "21j-g", sprites + 0x60000u, 0x10000u) &&
        load_exact(rom_dir, "21j-h", sprites + 0x70000u, 0x10000u);

    if (ok) {
        decode_chars(v, chars);
        decode_tiles_4bpp(v->tiles, 2048u, tiles, 0x40000u);
        decode_tiles_4bpp(v->sprites, 4096u, sprites, 0x80000u);
        memset(v->palette, 0, sizeof(v->palette));
        memset(v->fb, 0, sizeof(v->fb));
        v->frame_rendered = 0;
    }

    free(chars);
    free(tiles);
    free(sprites);
    return ok;
}

void ddragon_video_update_palette(DdragonVideo *v, uint16_t idx, uint8_t base, uint8_t ext) {
    /* MAME xBGR_444: raw = base | (ext << 8) => xxxxBBBB GGGGRRRR */
    if (idx < 512u) {
        uint32_t r = (uint32_t)(base & 0x0Fu) * 17u;
        uint32_t g = (uint32_t)((base >> 4) & 0x0Fu) * 17u;
        uint32_t b = (uint32_t)(ext & 0x0Fu) * 17u;
        v->palette[idx] = (r << 16) | (g << 8) | b;
    }
}

void ddragon_video_rebuild_palette(DdragonVideo *v, const uint8_t *mem) {
    for (uint16_t i = 0; i < 512u; i++) {
        ddragon_video_update_palette(v, i, mem[0x1000u + i], mem[0x1200u + i]);
    }
}

static void draw_sprite_16x16_line(const DdragonVideo *v, uint32_t *dst,
                                   int code, int color, int flipx, int flipy,
                                   int sx, int sy_sp, int line_y) {
    int py = line_y - sy_sp;
    if (py < 0 || py >= 16) {
        return;
    }
    int src_y = flipy ? (15 - py) : py;
    int pal_base = 128 + (color << 4);
    const uint8_t *row = v->sprites[code & 0xFFF][src_y];

    for (int px = 0; px < 16; px++) {
        int dx = sx + px;
        if (dx < 0 || dx >= DDRAGON_FB_W) {
            continue;
        }
        int src_x = flipx ? (15 - px) : px;
        uint8_t pen = row[src_x];
        if (pen != 0u) {
            dst[dx] = v->palette[pal_base + pen];
        }
    }
}

void ddragon_video_render_scanline(DdragonVideo *v, const uint8_t *mem, const DdragonHW *hw, int sy) {
    if (sy < 0 || sy >= DDRAGON_FB_H) {
        return;
    }
    uint32_t *dst = &v->fb[sy * DDRAGON_FB_W];
    int flip = hw->state.flip_screen ? 1 : 0;

    /* 1. BG layer (0x3000..0x37FF, 32x32 tiles of 16x16, colors 256..383, opaque, scrolldy = -8) */
    const uint8_t *bgram = &mem[0x3000];
    int scrollx = ((int)hw->state.scrollx_hi << 8) | (int)hw->state.scrollx_lo;
    int scrolly = ((int)hw->state.scrolly_hi << 8) | (int)hw->state.scrolly_lo;
    int wy = ((flip ? (239 - sy) : sy) + 8 + scrolly) & 511;
    int tile_row = wy >> 4;
    int py_base = wy & 15;
    int row_part = ((tile_row & 0x0F) << 4) | ((tile_row & 0x10) << 5);

    for (int sx = 0; sx < DDRAGON_FB_W; sx++) {
        int wx = ((flip ? (255 - sx) : sx) + scrollx) & 511;
        int tile_col = wx >> 4;
        int px_base = wx & 15;

        int tile_idx = (tile_col & 0x0F) | row_part | ((tile_col & 0x10) << 4);
        int off = tile_idx << 1;
        uint8_t attr = bgram[off];
        uint8_t lo   = bgram[off | 1];

        int code  = ((int)lo | (((int)attr & 7) << 8)) & 2047;
        int color = ((int)attr >> 3) & 7;
        int fx    = ((attr & 0x40u) != 0u) ^ flip;
        int fy    = ((attr & 0x80u) != 0u) ^ flip;
        int px    = fx ? (15 - px_base) : px_base;
        int py    = fy ? (15 - py_base) : py_base;

        dst[sx] = v->palette[256 + (color << 4) + v->tiles[code][py][px]];
    }

    /* 2. Sprites (0x2800..0x2FFF, 5-byte entries, colors 128..255, pen 0 transparent) */
    const uint8_t *src = &mem[0x2800];
    for (uint32_t i = 0; i < 0x800u; i += 5u) {
        int attr = src[i + 1];
        if ((attr & 0x80) == 0) {
            continue;
        }
        int sx    = 240 - (int)src[i + 4] + ((attr & 2) << 7);
        int sy_sp = 232 - (int)src[i + 0] + ((attr & 1) << 8);
        int size  = (attr & 0x30) >> 4;
        int flipx = (attr & 8) != 0;
        int flipy = (attr & 4) != 0;
        int dx    = -16;
        int dy    = -16;
        int color = ((int)src[i + 2] >> 4) & 7;
        int which = ((int)src[i + 3] | (((int)src[i + 2] & 0x0F) << 8)) & ~size;

        if (flip) {
            sx    = 240 - sx;
            sy_sp = 224 - sy_sp;
            flipx = !flipx;
            flipy = !flipy;
            dx    = -dx;
            dy    = -dy;
        }

        switch (size) {
            case 0:
                draw_sprite_16x16_line(v, dst, which, color, flipx, flipy, sx, sy_sp, sy);
                break;
            case 1:
                draw_sprite_16x16_line(v, dst, which + 0, color, flipx, flipy, sx, sy_sp + dy, sy);
                draw_sprite_16x16_line(v, dst, which + 1, color, flipx, flipy, sx, sy_sp, sy);
                break;
            case 2:
                draw_sprite_16x16_line(v, dst, which + 0, color, flipx, flipy, sx + dx, sy_sp, sy);
                draw_sprite_16x16_line(v, dst, which + 2, color, flipx, flipy, sx, sy_sp, sy);
                break;
            case 3:
                draw_sprite_16x16_line(v, dst, which + 0, color, flipx, flipy, sx + dx, sy_sp + dy, sy);
                draw_sprite_16x16_line(v, dst, which + 1, color, flipx, flipy, sx + dx, sy_sp, sy);
                draw_sprite_16x16_line(v, dst, which + 2, color, flipx, flipy, sx, sy_sp + dy, sy);
                draw_sprite_16x16_line(v, dst, which + 3, color, flipx, flipy, sx, sy_sp, sy);
                break;
        }
    }

    /* 3. FG layer (0x1800..0x1FFF, 32x32 tiles of 8x8, colors 0..127, pen 0 transparent, scrolldy = -8) */
    const uint8_t *fgram = &mem[0x1800];
    int fy = ((flip ? (239 - sy) : sy) + 8) & 255;
    int f_row = (fy >> 3) & 31;
    int f_py  = flip ? (7 - (fy & 7)) : (fy & 7);
    int f_row_base = f_row << 5;

    for (int sx = 0; sx < DDRAGON_FB_W; sx++) {
        int fx    = flip ? (255 - sx) : sx;
        int f_col = (fx >> 3) & 31;
        int f_px  = flip ? (7 - (fx & 7)) : (fx & 7);

        int off = (f_row_base | f_col) << 1;
        uint8_t attr = fgram[off];
        uint8_t lo   = fgram[off | 1];
        int code  = ((int)lo | (((int)attr & 7) << 8)) & 1023;
        int color = ((int)attr >> 5) & 7;

        uint8_t pen = v->chars[code][f_py][f_px];
        if (pen != 0u) {
            dst[sx] = v->palette[(color << 4) + pen];
        }
    }
}

void ddragon_video_render_full(DdragonVideo *v, const uint8_t *mem, const DdragonHW *hw) {
    for (int sy = 0; sy < DDRAGON_FB_H; sy++) {
        ddragon_video_render_scanline(v, mem, hw, sy);
    }
    v->frame_rendered = 1;
}

int ddragon_video_save_ppm(const DdragonVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", DDRAGON_FB_W, DDRAGON_FB_H);
    uint8_t row[DDRAGON_FB_W * 3];
    for (int y = 0; y < DDRAGON_FB_H; y++) {
        for (int x = 0; x < DDRAGON_FB_W; x++) {
            uint32_t c = v->fb[y * DDRAGON_FB_W + x];
            row[x * 3 + 0] = (uint8_t)((c >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((c >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(c & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

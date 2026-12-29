#include "video.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Clean-room Renegade video renderer (BSD-3-Clause).
 * Matches MAME src/mame/technos/renegade.cpp gfx layouts and layer order:
 *   1. Background 64x16 tilemap of 16x16 tiles (colors 192..255, scrollx)
 *   2. 128 sprite slots (0x200 bytes @ $2000..$21FF, colors 128..159)
 *   3. Foreground 32x32 tilemap of 8x8 chars (colors 0..31, pen 0 transparent)
 */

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

static inline uint8_t read_bit_be(const uint8_t *base, uint32_t bitpos) {
    return (uint8_t)((base[bitpos >> 3] >> (7u - (bitpos & 7u))) & 1u);
}

static void decode_chars(uint8_t *dst, const uint8_t *src) {
    /* charlayout: 1024 x 8x8, 3 bpp, plane={2,4,6}, x={1,0,65,64,129,128,193,192}, y={0..7}*8, stride=32*8 */
    static const uint32_t k_planes[3] = { 2u, 4u, 6u };
    static const uint32_t k_xoff[8]   = { 1u, 0u, 65u, 64u, 129u, 128u, 193u, 192u };

    for (uint32_t code = 0; code < 1024u; code++) {
        uint32_t cbase = code * (32u * 8u);
        uint8_t *out = &dst[code * 64u];
        for (uint32_t y = 0; y < 8u; y++) {
            uint32_t yoff = y * 8u;
            for (uint32_t x = 0; x < 8u; x++) {
                uint32_t base_bit = cbase + k_xoff[x] + yoff;
                uint8_t b0 = read_bit_be(src, base_bit + k_planes[0]); /* MSB */
                uint8_t b1 = read_bit_be(src, base_bit + k_planes[1]);
                uint8_t b2 = read_bit_be(src, base_bit + k_planes[2]); /* LSB */
                out[y * 8u + x] = (uint8_t)((b0 << 2) | (b1 << 1) | b2);
            }
        }
    }
}

static void decode_tile_group(uint8_t *dst, const uint8_t *src, int layout_idx) {
    /* tileslayout1..4: 256 x 16x16, 3 bpp, stride=64*8 */
    static const uint32_t k_planes[4][3] = {
        { 4u,              0x8000u * 8u + 0u,  0x8000u * 8u + 4u  }, /* layout 1 */
        { 0u,              0xC000u * 8u + 0u,  0xC000u * 8u + 4u  }, /* layout 2 */
        { 0x4000u * 8u + 4u, 0x10000u * 8u + 0u, 0x10000u * 8u + 4u }, /* layout 3 */
        { 0x4000u * 8u + 0u, 0x14000u * 8u + 0u, 0x14000u * 8u + 4u }, /* layout 4 */
    };
    static const uint32_t k_xoff[16] = {
        3u, 2u, 1u, 0u,
        16u * 8u + 3u, 16u * 8u + 2u, 16u * 8u + 1u, 16u * 8u + 0u,
        32u * 8u + 3u, 32u * 8u + 2u, 32u * 8u + 1u, 32u * 8u + 0u,
        48u * 8u + 3u, 48u * 8u + 2u, 48u * 8u + 1u, 48u * 8u + 0u,
    };
    const uint32_t *pl = k_planes[layout_idx & 3];

    for (uint32_t code = 0; code < 256u; code++) {
        uint32_t cbase = code * (64u * 8u);
        uint8_t *out = &dst[code * 256u];
        for (uint32_t y = 0; y < 16u; y++) {
            uint32_t yoff = y * 8u;
            for (uint32_t x = 0; x < 16u; x++) {
                uint32_t base_bit = cbase + k_xoff[x] + yoff;
                uint8_t b0 = read_bit_be(src, base_bit + pl[0]); /* MSB */
                uint8_t b1 = read_bit_be(src, base_bit + pl[1]);
                uint8_t b2 = read_bit_be(src, base_bit + pl[2]); /* LSB */
                out[y * 16u + x] = (uint8_t)((b0 << 2) | (b1 << 1) | b2);
            }
        }
    }
}

int renegade_video_load_roms(RenegadeVideo *v, const char *rom_dir) {
    static const char *const k_tile_roms[6] = {
        "n1-5.ic1", "n6-5.ic28", "n7-5.ic27",
        "n2-5.ic14", "n8-5.ic26", "n9-5.ic25",
    };
    static const char *const k_sprite_roms[12] = {
        "nh-5.bin", "nd-5.bin", "nj-5.bin", "nn-5.bin",
        "ne-5.bin", "nk-5.bin", "ni-5.bin", "nf-5.bin",
        "nl-5.bin", "no-5.bin", "ng-5.bin", "nm-5.bin",
    };

    uint8_t *chars_raw   = (uint8_t *)malloc(0x8000u);
    uint8_t *tiles_raw   = (uint8_t *)malloc(0x30000u);
    uint8_t *sprites_raw = (uint8_t *)malloc(0x60000u);
    if (!chars_raw || !tiles_raw || !sprites_raw) {
        free(chars_raw); free(tiles_raw); free(sprites_raw);
        return 0;
    }

    int ok = 1;
    ok = ok && load_exact(rom_dir, "nc-5.bin", chars_raw, 0x8000u);
    for (int i = 0; i < 6 && ok; i++) {
        ok = ok && load_exact(rom_dir, k_tile_roms[i], tiles_raw + (size_t)i * 0x8000u, 0x8000u);
    }
    for (int i = 0; i < 12 && ok; i++) {
        ok = ok && load_exact(rom_dir, k_sprite_roms[i], sprites_raw + (size_t)i * 0x8000u, 0x8000u);
    }

    if (ok) {
        decode_chars(v->chars, chars_raw);
        for (int b = 0; b < 8; b++) {
            decode_tile_group(&v->tiles[(size_t)b * 256u * 256u],
                              tiles_raw + (size_t)(b >> 2) * 0x18000u,
                              b & 3);
        }
        for (int b = 0; b < 16; b++) {
            decode_tile_group(&v->sprites[(size_t)b * 256u * 256u],
                              sprites_raw + (size_t)(b >> 2) * 0x18000u,
                              b & 3);
        }
    }

    free(chars_raw);
    free(tiles_raw);
    free(sprites_raw);
    memset(v->fb, 0, sizeof(v->fb));
    return ok;
}

static void draw_sprite_16x16(RenegadeVideo *v, const uint32_t *pal,
                              int bank, int code, int color,
                              int xflip, int yflip, int sx, int sy) {
    const uint8_t *pix = &v->sprites[((uint32_t)(bank & 15) * 256u + (uint32_t)(code & 255)) * 256u];
    uint32_t pbase = 128u + (uint32_t)(color & 3) * 8u;

    for (int py = 0; py < 16; py++) {
        int dy = sy + py;
        if (dy < 19 || dy > 256) {
            continue;
        }
        int row = yflip ? (15 - py) : py;
        uint32_t *dst_row = &v->fb[(dy - 19) * RENEGADE_FB_W];
        const uint8_t *src_row = &pix[row * 16];

        for (int px = 0; px < 16; px++) {
            int dx = sx + px;
            if (dx < 0 || dx >= RENEGADE_FB_W) {
                continue;
            }
            uint8_t pen = src_row[xflip ? (15 - px) : px];
            if (pen != 0u) {
                dst_row[dx] = pal[pbase + pen];
            }
        }
    }
}

void renegade_video_render(RenegadeVideo *v, const uint8_t *mem,
                           uint16_t scrollx, uint8_t flip_screen) {
    /* 1. Build 256-entry xBGR_444 palette ($3000..$30FF = RG, $3100..$31FF = B) */
    uint32_t pal[256];
    for (int i = 0; i < 256; i++) {
        uint8_t rg = mem[0x3000 + i];
        uint8_t bl = mem[0x3100 + i];
        uint32_t r = (uint32_t)(rg & 0x0Fu) * 17u;
        uint32_t g = (uint32_t)((rg >> 4) & 0x0Fu) * 17u;
        uint32_t b = (uint32_t)(bl & 0x0Fu) * 17u;
        pal[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }

    int flip = flip_screen ? 1 : 0;

    /* 2. Background 64x16 tilemap (1024x256, 16x16 tiles, colors 192..255)
     *    scrolldx(256, 0), scrolldy(10, 10)
     */
    const uint8_t *bg_vram = &mem[0x2800];
    int eff_sx = flip ? (-(int)scrollx) : ((int)scrollx - 256);
    int eff_sy = 10;

    for (int fy = 0; fy < RENEGADE_FB_H; fy++) {
        int scr_y = fy + 19;
        int map_y = flip ? (255 - ((scr_y + eff_sy) & 255)) : ((scr_y - eff_sy) & 255);
        int trow  = map_y >> 4;
        int ty    = map_y & 15;
        uint32_t *dst_row = &v->fb[fy * RENEGADE_FB_W];

        for (int fx = 0; fx < RENEGADE_FB_W; fx++) {
            int map_x = flip ? (1023 - ((fx - eff_sx) & 1023)) : ((fx + eff_sx) & 1023);
            int tcol  = map_x >> 4;
            int tx    = map_x & 15;
            int tidx  = trow * 64 + tcol;
            uint8_t code  = bg_vram[tidx];
            uint8_t attr  = bg_vram[tidx + 0x400];
            uint32_t bank = attr & 7u;
            uint32_t pbase = 192u + (uint32_t)(attr >> 5) * 8u;
            uint8_t pen = v->tiles[(bank * 256u + code) * 256u + (uint32_t)(ty * 16 + tx)];
            dst_row[fx] = pal[pbase + pen];
        }
    }

    /* 3. Sprites (forward order over 0x200 bytes = 128 entries, matches renegade.cpp:277) */
    const uint8_t *spr = &mem[0x2000];
    for (int offs = 0; offs < 0x200; offs += 4) {
        int sy   = 234 - (int)spr[offs];
        int attr = spr[offs + 1];
        int code = spr[offs + 2];
        int sx   = (int)spr[offs + 3];
        int bank = attr & 0x0F;
        int color = (attr >> 4) & 3;
        int xflip = (attr & 0x40) ? 1 : 0;

        if (sx > 248) sx -= 256;
        if (sy < 0)   sy += 256;

        if (flip) {
            sx = 240 - sx;
            sy = 260 - sy;
            xflip = !xflip;
        }

        if (attr & 0x80) {
            /* Big 16x32 sprite */
            draw_sprite_16x16(v, pal, bank, code | 1, color, xflip, flip,
                              sx, sy + (flip ? -16 : 16));
        } else {
            sy += (flip ? -16 : 16);
        }
        draw_sprite_16x16(v, pal, bank, code, color, xflip, flip, sx, sy);
    }

    /* 4. Foreground 32x32 text layer (8x8 chars, colors 0..31, pen 0 transparent, scrolldy=10) */
    const uint8_t *fg_vram = &mem[0x1800];
    for (int fy = 0; fy < RENEGADE_FB_H; fy++) {
        int scr_y = fy + 19;
        int map_y = flip ? (255 - ((scr_y + 10) & 255)) : ((scr_y - 10) & 255);
        int trow  = map_y >> 3;
        int ty    = map_y & 7;
        uint32_t *dst_row = &v->fb[fy * RENEGADE_FB_W];

        for (int fx = 0; fx < RENEGADE_FB_W; fx++) {
            int map_x = flip ? (255 - fx) : fx;
            int tcol  = map_x >> 3;
            int tx    = map_x & 7;
            int tidx  = trow * 32 + tcol;
            uint8_t lo   = fg_vram[tidx];
            uint8_t attr = fg_vram[tidx + 0x400];
            uint32_t code  = ((uint32_t)(attr & 3u) << 8) | lo;
            uint32_t pbase = (uint32_t)(attr >> 6) * 8u;
            uint8_t pen = v->chars[code * 64u + (uint32_t)(ty * 8 + tx)];
            if (pen != 0u) {
                dst_row[fx] = pal[pbase + pen];
            }
        }
    }
}

const uint32_t *renegade_video_framebuffer(const RenegadeVideo *v) {
    return v->fb;
}

int renegade_video_save_ppm(const RenegadeVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", RENEGADE_FB_W, RENEGADE_FB_H);
    uint8_t row[RENEGADE_FB_W * 3];
    for (int y = 0; y < RENEGADE_FB_H; y++) {
        for (int x = 0; x < RENEGADE_FB_W; x++) {
            uint32_t p = v->fb[y * RENEGADE_FB_W + x];
            row[x * 3 + 0] = (uint8_t)((p >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((p >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(p & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

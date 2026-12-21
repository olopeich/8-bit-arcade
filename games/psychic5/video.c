#include "video.h"

#include <stdio.h>
#include <string.h>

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

static void decode_16x16_packed(uint8_t dst[1024][16][16], const uint8_t *src) {
    /* MAME psychic5.cpp:1172-1181 spritelayout (4bpp packed MSB, 2x2 col-major) */
    for (int code = 0; code < 1024; code++) {
        int base = code * 128;
        for (int y = 0; y < 16; y++) {
            int yoff = y * 4;
            for (int x = 0; x < 16; x++) {
                int off = base + ((x & 8) ? 64 : 0) + yoff + ((x & 7) >> 1);
                uint8_t b = src[off];
                dst[code][y][x] = (uint8_t)((x & 1) ? (b & 0x0Fu) : (b >> 4));
            }
        }
    }
}

static void decode_8x8_packed(uint8_t dst[1024][8][8], const uint8_t *src) {
    /* MAME psychic5.cpp:1161-1170 charlayout (4bpp packed MSB) */
    for (int code = 0; code < 1024; code++) {
        int base = code * 32;
        for (int y = 0; y < 8; y++) {
            for (int x = 0; x < 8; x++) {
                uint8_t b = src[base + y * 4 + (x >> 1)];
                dst[code][y][x] = (uint8_t)((x & 1) ? (b & 0x0Fu) : (b >> 4));
            }
        }
    }
}

int psychic5_video_load_roms(Psychic5Video *v, const char *rom_dir) {
    static uint8_t spr_rom[0x20000];
    static uint8_t bg_rom[0x20000];
    static uint8_t fg_rom[0x08000];

    memset(v, 0, sizeof(*v));

    if (!load_exact(rom_dir, "p5b", &spr_rom[0x00000], 0x10000)) return 0;
    if (!load_exact(rom_dir, "p5c", &spr_rom[0x10000], 0x10000)) return 0;
    if (!load_exact(rom_dir, "p5g", &bg_rom[0x00000],  0x10000)) return 0;
    if (!load_exact(rom_dir, "p5h", &bg_rom[0x10000],  0x10000)) return 0;
    if (!load_exact(rom_dir, "p5f", fg_rom,            0x08000)) return 0;

    decode_16x16_packed(v->sprites, spr_rom);
    decode_16x16_packed(v->bg_tiles, bg_rom);
    decode_8x8_packed(v->fg_chars, fg_rom);
    return 1;
}

/* Jaleco color blend (MAME jalblend.cpp:69-93) */
static inline uint32_t jalblend_rgb(int r, int g, int b, int ir, int ig, int ib, uint8_t alpha) {
    if (alpha & 4u) { r -= ir; if (r < 0) r = 0; } else { r += ir; if (r > 255) r = 255; }
    if (alpha & 2u) { g -= ig; if (g < 0) g = 0; } else { g += ig; if (g > 255) g = 255; }
    if (alpha & 1u) { b -= ib; if (b < 0) b = 0; } else { b += ib; if (b > 255) b = 255; }
    return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void build_palettes(Psychic5Video *v, const Psychic5HW *hw) {
    /* Sprite & TX palettes (psychic5.cpp:498-506) */
    for (int i = 0; i < 256; i++) {
        uint8_t lo = hw->pal_sp[i * 2];
        uint8_t hi = hw->pal_sp[i * 2 + 1];
        uint32_t r = (uint32_t)((lo >> 4) * 0x11);
        uint32_t g = (uint32_t)((lo & 0x0Fu) * 0x11);
        uint32_t b = (uint32_t)((hi >> 4) * 0x11);
        uint32_t a = (uint32_t)(hi & 0x0Fu);
        v->sp_pal[i] = (a << 24) | (r << 16) | (g << 8) | b;
    }

    for (int i = 0; i < 256; i++) {
        uint8_t lo = hw->pal_tx[i * 2];
        uint8_t hi = hw->pal_tx[i * 2 + 1];
        uint32_t r = (uint32_t)((lo >> 4) * 0x11);
        uint32_t g = (uint32_t)((lo & 0x0Fu) * 0x11);
        uint32_t b = (uint32_t)((hi >> 4) * 0x11);
        v->tx_pal[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }

    /* BG palette with global intensity & greyscale mode (psychic5.cpp:508-554) */
    uint16_t intensity = (uint16_t)hw->pal_sp[0x1FF] | ((uint16_t)hw->pal_sp[0x1FE] << 8);
    int ir = (int)(((intensity >> 12) & 0x0Fu) * 0x11u);
    int ig = (int)(((intensity >>  8) & 0x0Fu) * 0x11u);
    int ib = (int)(((intensity >>  4) & 0x0Fu) * 0x11u);
    uint8_t ix = (uint8_t)(intensity & 0x0Fu);
    int grey_mode = (hw->bg_control[4] & 2u) != 0u;
    int title_mode = (hw->title_screen & 1u) != 0u;

    for (int i = 0; i < 256; i++) {
        uint8_t lo = hw->pal_bg[i * 2];
        uint8_t hi = hw->pal_bg[i * 2 + 1];
        int r = (int)((lo >> 4) * 0x11);
        int g = (int)((lo & 0x0Fu) * 0x11);
        int b = (int)((hi >> 4) * 0x11);

        if (grey_mode) {
            int val = (r + g + b) / 3;
            v->bg_pal[i] = jalblend_rgb(val, val, val, ir, ig, ib, ix);
        } else if (!title_mode) {
            v->bg_pal[i] = jalblend_rgb(r, g, b, ir, ig, ib, ix);
        } else {
            v->bg_pal[i] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
}

static void draw_sprite_tile(Psychic5Video *v, int code, int color, int flipx, int flipy, int sx0, int sy0) {
    const uint32_t *pal = &v->sp_pal[color << 4];
    for (int dy = 0; dy < 16; dy++) {
        int sy = sy0 + dy;
        if (sy < 16 || sy >= 240) continue;
        int py = flipy ? (15 - dy) : dy;
        uint32_t *dst_row = &v->native_fb[(sy - 16) * PSYCHIC5_NATIVE_W];

        for (int dx = 0; dx < 16; dx++) {
            int sx = sx0 + dx;
            if (sx < 0 || sx >= PSYCHIC5_NATIVE_W) continue;
            int px = flipx ? (15 - dx) : dx;
            uint8_t pix = v->sprites[code & 1023][py][px];
            if (pix == 15u) continue;
            uint32_t col = pal[pix];
            uint8_t alpha = (uint8_t)((col >> 24) & 0x0Fu);
            if (alpha & 8u) {
                uint32_t dst = dst_row[sx];
                int dr = (int)((dst >> 16) & 0xFFu);
                int dg = (int)((dst >> 8) & 0xFFu);
                int db = (int)(dst & 0xFFu);
                int sr = (int)((col >> 16) & 0xFFu);
                int sg = (int)((col >> 8) & 0xFFu);
                int sb = (int)(col & 0xFFu);
                dst_row[sx] = jalblend_rgb(dr, dg, db, sr, sg, sb, alpha);
            } else {
                dst_row[sx] = 0xFF000000u | (col & 0x00FFFFFFu);
            }
        }
    }
}

void psychic5_video_render_frame(Psychic5Video *v, const Z80CPU *cpu, Psychic5HW *hw) {
    const uint8_t *sram = &cpu->mem[0xF200];
    int flip = hw->flip_screen ? 1 : 0;
    int title_mode = (hw->title_screen & 1u) != 0u;

    build_palettes(v, hw);

    for (int i = 0; i < PSYCHIC5_NATIVE_W * PSYCHIC5_NATIVE_H; i++) {
        v->native_fb[i] = 0xFF000000u;
    }

    /* 1. Background tilemap (64x32 16x16 tiles, TILEMAP_SCAN_COLS) */
    if (hw->bg_control[4] & 1u) {
        int cmin_x = 0, cmax_x = 255, cmin_y = 16, cmax_y = 239;

        if (!title_mode) {
            hw->bg_clip_mode = 0u;
            hw->sx1 = hw->sy1 = hw->sy2 = 0;
        } else {
            int sy1_old = hw->sy1;
            int sx1_old = hw->sx1;
            int sy2_old = hw->sy2;

            hw->sy1 = (int)sram[11];
            hw->sx1 = (int)sram[12];
            hw->sy2 = (int)sram[11 + 128];

            switch (hw->bg_clip_mode) {
                case  0: case  4: if (sy1_old != hw->sy1) hw->bg_clip_mode++; break;
                case  2: case  6: if (sy2_old != hw->sy2) hw->bg_clip_mode++; break;
                case  8: case 10:
                case 12: case 14: if (sx1_old != hw->sx1) hw->bg_clip_mode++; break;
                case  1: case  5: if (hw->sy1 == 0xF0) hw->bg_clip_mode++; break;
                case  3: case  7: if (hw->sy2 == 0xF0) hw->bg_clip_mode++; break;
                case  9: case 11: if (hw->sx1 == 0xF0) hw->bg_clip_mode++; break;
                case 13: case 15: if (sx1_old == 0xF0) hw->bg_clip_mode++; /* fallthrough */
                case 16: if (hw->sy1 != 0x00) hw->bg_clip_mode = 0u; break;
            }

            switch (hw->bg_clip_mode) {
                case  0: case  4: case  8: case 12: case 16:
                    cmin_x = 0; cmax_x = -1; cmin_y = 0; cmax_y = -1;
                    break;
                case  1: if (hw->sy1 > cmin_y) cmin_y = hw->sy1; break;
                case  3: if (hw->sy2 < cmax_y) cmax_y = hw->sy2; break;
                case  5: if (hw->sy1 < cmax_y) cmax_y = hw->sy1; break;
                case  7: if (hw->sy2 > cmin_y) cmin_y = hw->sy2; break;
                case  9: case 15: if (hw->sx1 > cmin_x) cmin_x = hw->sx1; break;
                case 11: case 13: if (hw->sx1 < cmax_x) cmax_x = hw->sx1; break;
            }

            if (flip && cmax_x >= cmin_x && cmax_y >= cmin_y) {
                int nx0 = 255 - cmax_x, nx1 = 255 - cmin_x;
                int ny0 = 255 - cmax_y, ny1 = 255 - cmin_y;
                cmin_x = nx0; cmax_x = nx1; cmin_y = ny0; cmax_y = ny1;
            }
        }

        if (cmin_y < 16) cmin_y = 16;
        if (cmax_y > 239) cmax_y = 239;
        if (cmin_x < 0) cmin_x = 0;
        if (cmax_x > 255) cmax_x = 255;

        int scrollx = (int)hw->bg_control[0] | ((int)hw->bg_control[1] << 8);
        int scrolly = (int)hw->bg_control[2] | ((int)hw->bg_control[3] << 8);

        for (int sy = cmin_y; sy <= cmax_y; sy++) {
            int ty_src = flip ? (255 - sy) : sy;
            int my = (ty_src + scrolly) & 511;
            int row = my >> 4;
            uint32_t *dst_row = &v->native_fb[(sy - 16) * PSYCHIC5_NATIVE_W];

            for (int sx = cmin_x; sx <= cmax_x; sx++) {
                int tx_src = flip ? (255 - sx) : sx;
                int mx = (tx_src + scrollx) & 1023;
                int col = mx >> 4;
                int offs = ((col << 5) | row) << 1;
                uint8_t attr = hw->bg_videoram[offs + 1];
                int code = (int)hw->bg_videoram[offs] | (((int)attr & 0xC0) << 2);
                int color = (int)(attr & 0x0Fu);
                int px = mx & 15;
                int py = my & 15;
                if (attr & 0x10u) px = 15 - px;
                if (attr & 0x20u) py = 15 - py;
                dst_row[sx] = v->bg_pal[(color << 4) | v->bg_tiles[code][py][px]];
            }
        }
    }

    /* 2. Sprites (96 entries, 16x16 or 32x32, Jaleco blend, psychic5.cpp:689-735) */
    if (!title_mode) {
        for (int offs = 0; offs < 0x600; offs += 16) {
            uint8_t attr = sram[offs + 13];
            if (attr & 0x02u) continue;
            int code = (int)sram[offs + 14] | (((int)attr & 0xC0) << 2);
            int color = (int)(sram[offs + 15] & 0x0Fu);
            int fx = (attr & 0x10u) != 0u;
            int fy = (attr & 0x20u) != 0u;
            int sx = (int)sram[offs + 12];
            int sy = (int)sram[offs + 11];
            int is32 = (attr & 0x08u) != 0u;

            if (attr & 0x01u) sx -= 256;
            if (attr & 0x04u) sy -= 256;

            if (flip) {
                sx = 224 - sx;
                sy = 224 - sy;
                fx = !fx;
                fy = !fy;
            }

            if (is32) {
                int x0 = fx ? 2 : 0;
                int x1 = fx ? 0 : 2;
                int y0 = fy ? 1 : 0;
                int y1 = fy ? 0 : 1;
                draw_sprite_tile(v, code + x0 + y0, color, fx, fy, sx,      sy);
                draw_sprite_tile(v, code + x0 + y1, color, fx, fy, sx,      sy + 16);
                draw_sprite_tile(v, code + x1 + y0, color, fx, fy, sx + 16, sy);
                draw_sprite_tile(v, code + x1 + y1, color, fx, fy, sx + 16, sy + 16);
            } else {
                if (flip) {
                    draw_sprite_tile(v, code, color, fx, fy, sx + 16, sy + 16);
                } else {
                    draw_sprite_tile(v, code, color, fx, fy, sx, sy);
                }
            }
        }
    }

    /* 3. Foreground text layer (32x32 8x8 tiles, TILEMAP_SCAN_COLS, transpen 15) */
    for (int ny = 0; ny < PSYCHIC5_NATIVE_H; ny++) {
        int sy = 16 + ny;
        int ty_src = flip ? (255 - sy) : sy;
        int row = ty_src >> 3;
        uint32_t *dst_row = &v->native_fb[ny * PSYCHIC5_NATIVE_W];

        for (int sx = 0; sx < PSYCHIC5_NATIVE_W; sx++) {
            int tx_src = flip ? (255 - sx) : sx;
            int col = tx_src >> 3;
            int offs = ((col << 5) | row) << 1;
            uint8_t attr = hw->fg_videoram[offs + 1];
            int code = (int)hw->fg_videoram[offs] | (((int)attr & 0xC0) << 2);
            int color = (int)(attr & 0x0Fu);
            int px = tx_src & 7;
            int py = ty_src & 7;
            if (attr & 0x10u) px = 7 - px;
            if (attr & 0x20u) py = 7 - py;
            uint8_t pix = v->fg_chars[code][py][px];
            if (pix != 15u) {
                dst_row[sx] = v->tx_pal[(color << 4) | pix];
            }
        }
    }

    /* 4. Rotate native 256x224 -> vertical ROT270 224x256 */
    for (int ny = 0; ny < PSYCHIC5_NATIVE_H; ny++) {
        const uint32_t *src_row = &v->native_fb[ny * PSYCHIC5_NATIVE_W];
        int out_x = ny;
        for (int nx = 0; nx < PSYCHIC5_NATIVE_W; nx++) {
            int out_y = 255 - nx;
            v->fb[out_y * PSYCHIC5_FB_W + out_x] = src_row[nx];
        }
    }
}

int psychic5_video_save_ppm(const Psychic5Video *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open PPM for write: %s\n", path);
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", PSYCHIC5_FB_W, PSYCHIC5_FB_H);
    uint8_t row[PSYCHIC5_FB_W * 3];
    for (int y = 0; y < PSYCHIC5_FB_H; y++) {
        const uint32_t *src = &v->fb[y * PSYCHIC5_FB_W];
        for (int x = 0; x < PSYCHIC5_FB_W; x++) {
            uint32_t p = src[x];
            row[x * 3 + 0] = (uint8_t)((p >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((p >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(p & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

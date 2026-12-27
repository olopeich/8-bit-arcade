#include "video.h"
#include "hw.h"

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

static inline uint8_t read_bit_be(const uint8_t *base, int bit_off) {
    return (uint8_t)((base[bit_off >> 3] >> (7 - (bit_off & 7))) & 1u);
}

static void decode_fg_tiles(BombjackVideo *v, const uint8_t *rom) {
    /* MAME bombjack.cpp layout_8x8: 3 planes x 4 KB (512 tiles) */
    for (int t = 0; t < 512; t++) {
        for (int y = 0; y < 8; y++) {
            uint32_t off = (uint32_t)t * 8u + (uint32_t)y;
            uint8_t p0 = rom[0x0000u + off];
            uint8_t p1 = rom[0x1000u + off];
            uint8_t p2 = rom[0x2000u + off];
            uint8_t *dst = &v->fg_tiles[t][y * 8];
            for (int x = 0; x < 8; x++) {
                int sh = 7 - x;
                uint8_t b2 = (p0 >> sh) & 1u;
                uint8_t b1 = (p1 >> sh) & 1u;
                uint8_t b0 = (p2 >> sh) & 1u;
                dst[x] = (uint8_t)((b2 << 2) | (b1 << 1) | b0);
            }
        }
    }
}

static void decode_16x16_set(uint8_t dst[][256], const uint8_t *rom, int count) {
    /* MAME bombjack.cpp layout_16x16: 3 planes x 8 KB (256 tiles/sprites) */
    static const int xoff[16] = {
        0, 1, 2, 3, 4, 5, 6, 7,
        64, 65, 66, 67, 68, 69, 70, 71
    };
    static const int yoff[16] = {
        0, 8, 16, 24, 32, 40, 48, 56,
        128, 136, 144, 152, 160, 168, 176, 184
    };
    for (int t = 0; t < count; t++) {
        int base_bit = t * 32 * 8;
        for (int y = 0; y < 16; y++) {
            for (int x = 0; x < 16; x++) {
                int bo = base_bit + xoff[x] + yoff[y];
                uint8_t b2 = read_bit_be(rom + 0x0000u, bo);
                uint8_t b1 = read_bit_be(rom + 0x2000u, bo);
                uint8_t b0 = read_bit_be(rom + 0x4000u, bo);
                dst[t][y * 16 + x] = (uint8_t)((b2 << 2) | (b1 << 1) | b0);
            }
        }
    }
}

static void decode_32x32_sprites(uint8_t dst[][1024], const uint8_t *rom, int count) {
    /* MAME bombjack.cpp layout_32x32: 3 planes x 8 KB (64 sprites) */
    static const int xoff[32] = {
        0, 1, 2, 3, 4, 5, 6, 7,
        64, 65, 66, 67, 68, 69, 70, 71,
        256, 257, 258, 259, 260, 261, 262, 263,
        320, 321, 322, 323, 324, 325, 326, 327
    };
    static const int yoff[32] = {
        0, 8, 16, 24, 32, 40, 48, 56,
        128, 136, 144, 152, 160, 168, 176, 184,
        512, 520, 528, 536, 544, 552, 560, 568,
        640, 648, 656, 664, 672, 680, 688, 696
    };
    for (int s = 0; s < count; s++) {
        int base_bit = s * 128 * 8;
        for (int y = 0; y < 32; y++) {
            for (int x = 0; x < 32; x++) {
                int bo = base_bit + xoff[x] + yoff[y];
                uint8_t b2 = read_bit_be(rom + 0x0000u, bo);
                uint8_t b1 = read_bit_be(rom + 0x2000u, bo);
                uint8_t b0 = read_bit_be(rom + 0x4000u, bo);
                dst[s][y * 32 + x] = (uint8_t)((b2 << 2) | (b1 << 1) | b0);
            }
        }
    }
}

int bombjack_video_load_roms(BombjackVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));

    uint8_t fg_raw[0x3000];
    uint8_t bg_raw[0x6000];
    uint8_t spr_raw[0x6000];

    if (!load_exact(rom_dir, "03_e08t.bin", &fg_raw[0x0000], 0x1000)) return 0;
    if (!load_exact(rom_dir, "04_h08t.bin", &fg_raw[0x1000], 0x1000)) return 0;
    if (!load_exact(rom_dir, "05_k08t.bin", &fg_raw[0x2000], 0x1000)) return 0;

    if (!load_exact(rom_dir, "06_l08t.bin", &bg_raw[0x0000], 0x2000)) return 0;
    if (!load_exact(rom_dir, "07_n08t.bin", &bg_raw[0x2000], 0x2000)) return 0;
    if (!load_exact(rom_dir, "08_r08t.bin", &bg_raw[0x4000], 0x2000)) return 0;

    if (!load_exact(rom_dir, "16_m07b.bin", &spr_raw[0x0000], 0x2000)) return 0;
    if (!load_exact(rom_dir, "15_l07b.bin", &spr_raw[0x2000], 0x2000)) return 0;
    if (!load_exact(rom_dir, "14_j07b.bin", &spr_raw[0x4000], 0x2000)) return 0;

    if (!load_exact(rom_dir, "02_p04t.bin", &v->bgmaps[0x0000], 0x1000)) return 0;
    memcpy(&v->bgmaps[0x1000], &v->bgmaps[0x0000], 0x1000); /* ROM_RELOAD */

    decode_fg_tiles(v, fg_raw);
    decode_16x16_set(v->bg_tiles, bg_raw, 256);
    decode_16x16_set(v->spr16, spr_raw, 256);
    decode_32x32_sprites(v->spr32, spr_raw, 64);
    return 1;
}

static void update_palette(BombjackVideo *v, const uint8_t *pram) {
    /* MAME palette_device::xBGR_444 (xxxxBBBBGGGGRRRR, little-endian 16-bit) */
    for (int i = 0; i < 128; i++) {
        uint16_t raw = (uint16_t)(pram[i * 2] | ((uint16_t)pram[i * 2 + 1] << 8));
        uint32_t r = (uint32_t)(raw & 0x0Fu) * 17u;
        uint32_t g = (uint32_t)((raw >> 4) & 0x0Fu) * 17u;
        uint32_t b = (uint32_t)((raw >> 8) & 0x0Fu) * 17u;
        v->pal[i] = (r << 16) | (g << 8) | b;
    }
}

static void draw_sprite(BombjackVideo *v, const uint8_t *pix, int size,
                        int color_base, int xpos, int ypos, int flipx, int flipy) {
    for (int sy = 0; sy < size; sy++) {
        int dy = ypos + sy;
        if (dy < BOMBJACK_VIS_Y0 || dy >= BOMBJACK_VIS_Y0 + BOMBJACK_VIS_H) {
            continue;
        }
        int row = flipy ? (size - 1 - sy) : sy;
        const uint8_t *src = &pix[row * size];
        uint32_t *dst = &v->native_fb[dy * BOMBJACK_NATIVE_W];
        for (int sx = 0; sx < size; sx++) {
            int dx = xpos + sx;
            if ((unsigned)dx >= BOMBJACK_NATIVE_W) {
                continue;
            }
            int col = flipx ? (size - 1 - sx) : sx;
            uint8_t pen = src[col];
            if (pen != 0u) {
                dst[dx] = v->pal[(color_base + pen) & 0x7Fu];
            }
        }
    }
}

void bombjack_video_render(BombjackVideo *v, const Z80CPU *cpu, const BombjackHW *hw) {
    update_palette(v, hw->paletteram);

    const int flip = (hw->flip & 1u) != 0u;
    const uint32_t bg_fill = v->pal[0];
    for (int i = 0; i < BOMBJACK_NATIVE_W * BOMBJACK_NATIVE_H; i++) {
        v->native_fb[i] = bg_fill;
    }

    /* 1. Background 16x16 tilemap (enabled when bg_image bit 4 is set) */
    if (hw->bg_image & 0x10u) {
        int img_base = ((int)(hw->bg_image & 0x0Fu)) << 9;
        for (int tr = 0; tr < 16; tr++) {
            for (int tc = 0; tc < 16; tc++) {
                int idx = img_base | (tr * 16 + tc);
                uint8_t code = v->bgmaps[idx];
                uint8_t attr = v->bgmaps[idx + 0x100];
                int color_base = (attr & 0x0Fu) << 3;
                int flipx = flip;
                int flipy = ((attr & 0x80u) != 0u) ^ flip;
                int ox = flip ? ((15 - tc) * 16) : (tc * 16);
                int oy = flip ? ((15 - tr) * 16) : (tr * 16);
                const uint8_t *tile = v->bg_tiles[code];
                for (int sy = 0; sy < 16; sy++) {
                    int dy = oy + sy;
                    if (dy < BOMBJACK_VIS_Y0 || dy >= BOMBJACK_VIS_Y0 + BOMBJACK_VIS_H) {
                        continue;
                    }
                    int srow = flipy ? (15 - sy) : sy;
                    uint32_t *dst = &v->native_fb[dy * BOMBJACK_NATIVE_W + ox];
                    const uint8_t *src = &tile[srow * 16];
                    for (int sx = 0; sx < 16; sx++) {
                        int scol = flipx ? (15 - sx) : sx;
                        dst[sx] = v->pal[(color_base + src[scol]) & 0x7Fu];
                    }
                }
            }
        }
    }

    /* 2. Foreground 32x32 tilemap (8x8 tiles, pen 0 transparent) */
    const uint8_t *vram = &cpu->mem[0x9000u];
    const uint8_t *cram = &cpu->mem[0x9400u];
    for (int tr = 0; tr < 32; tr++) {
        for (int tc = 0; tc < 32; tc++) {
            int idx = tr * 32 + tc;
            uint8_t attr = cram[idx];
            int code = (int)vram[idx] | (((int)(attr & 0x10u)) << 4);
            int color_base = (attr & 0x0Fu) << 3;
            int ox = flip ? ((31 - tc) * 8) : (tc * 8);
            int oy = flip ? ((31 - tr) * 8) : (tr * 8);
            const uint8_t *tile = v->fg_tiles[code & 0x1FF];
            for (int sy = 0; sy < 8; sy++) {
                int dy = oy + sy;
                if (dy < BOMBJACK_VIS_Y0 || dy >= BOMBJACK_VIS_Y0 + BOMBJACK_VIS_H) {
                    continue;
                }
                int srow = flip ? (7 - sy) : sy;
                uint32_t *dst = &v->native_fb[dy * BOMBJACK_NATIVE_W + ox];
                const uint8_t *src = &tile[srow * 8];
                for (int sx = 0; sx < 8; sx++) {
                    int scol = flip ? (7 - sx) : sx;
                    uint8_t pen = src[scol];
                    if (pen != 0u) {
                        dst[sx] = v->pal[(color_base + pen) & 0x7Fu];
                    }
                }
            }
        }
    }

    /* 3. Sprites 31 down to 8 (MAME bombjack.cpp:354-391) */
    int rev = (hw->spritectrl[0] > hw->spritectrl[1]) ? 1 : 0;
    int lo_idx = hw->spritectrl[rev];
    int hi_idx = hw->spritectrl[rev ^ 1];
    for (int sprite = 31; sprite > 7; sprite--) {
        int offs = sprite * 4;
        int code = hw->spriteram[offs];
        int attr = hw->spriteram[offs + 1];
        int color_base = (attr & 0x0Fu) << 3;
        int flipx = (attr & 0x40u) != 0u;
        int flipy = (attr & 0x80u) != 0u;
        int ypos = hw->spriteram[offs + 2];
        int xpos = hw->spriteram[offs + 3];

        int s_idx = sprite >> 1;
        int large = (s_idx > lo_idx) && (s_idx <= hi_idx);
        if (large) {
            if (sprite & 1) {
                continue;
            }
            code |= 0x40;
        }

        int vpos = large ? (240 - 16) : 240;
        ypos = (vpos + 1) - ypos;
        if (flip) {
            xpos = vpos - xpos;
            ypos = vpos - ypos;
            flipx = !flipx;
            flipy = !flipy;
        }

        if (large) {
            draw_sprite(v, v->spr32[code & 0x3F], 32, color_base, xpos, ypos, flipx, flipy);
        } else {
            draw_sprite(v, v->spr16[code & 0xFF], 16, color_base, xpos, ypos, flipx, flipy);
        }
    }

    /* 4. Rotate visible 256x224 -> ROT90 portrait 224x256 */
    for (int ny = 0; ny < BOMBJACK_VIS_H; ny++) {
        const uint32_t *src_row = &v->native_fb[(BOMBJACK_VIS_Y0 + ny) * BOMBJACK_NATIVE_W];
        int out_x = (BOMBJACK_FB_W - 1) - ny;
        for (int nx = 0; nx < BOMBJACK_NATIVE_W; nx++) {
            v->fb[nx * BOMBJACK_FB_W + out_x] = src_row[nx];
        }
    }
}

int bombjack_video_save_ppm(const BombjackVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }

    fprintf(fp, "P6\n%d %d\n255\n", BOMBJACK_FB_W, BOMBJACK_FB_H);
    uint8_t row_rgb[BOMBJACK_FB_W * 3];
    for (int y = 0; y < BOMBJACK_FB_H; y++) {
        const uint32_t *src = &v->fb[y * BOMBJACK_FB_W];
        for (int x = 0; x < BOMBJACK_FB_W; x++) {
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

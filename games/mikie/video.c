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

static void compute_weights(const int r[4], double pulldown, double w[4]) {
    double g_sum = 1.0 / pulldown;
    for (int i = 0; i < 4; i++) {
        g_sum += 1.0 / (double)r[i];
    }
    double max_v = 0.0;
    for (int i = 0; i < 4; i++) {
        w[i] = (1.0 / (double)r[i]) / g_sum;
        max_v += w[i];
    }
    double scale = (max_v > 0.0) ? (255.0 / max_v) : 0.0;
    for (int i = 0; i < 4; i++) {
        w[i] *= scale;
    }
}

static int combine_res_weights(const double w[4], uint8_t bits) {
    double sum = 0.0;
    for (int i = 0; i < 4; i++) {
        if ((bits >> i) & 1u) {
            sum += w[i];
        }
    }
    int v = (int)(sum + 0.5);
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    return v;
}

static void build_palette(MikieVideo *v, const uint8_t *proms) {
    /* MAME mikie.cpp:135-188:
     *   resistances = {2200, 1000, 470, 220}, pulldown = 470
     *   0x000: R (01i_d19.bin), 0x100: G (03i_d21.bin), 0x200: B (02i_d20.bin)
     *   0x300: char LUT (12h_d22.bin), 0x400: sprite LUT (f09_d18.bin)
     */
    static const int resistances[4] = { 2200, 1000, 470, 220 };
    double weights[4];
    compute_weights(resistances, 470.0, weights);

    uint32_t indirect[256];
    for (int i = 0; i < 256; i++) {
        int r = combine_res_weights(weights, (uint8_t)(proms[i + 0x000] & 0x0Fu));
        int g = combine_res_weights(weights, (uint8_t)(proms[i + 0x100] & 0x0Fu));
        int b = combine_res_weights(weights, (uint8_t)(proms[i + 0x200] & 0x0Fu));
        indirect[i] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }

    const uint8_t *char_lut = &proms[0x300];
    const uint8_t *spr_lut  = &proms[0x400];

    for (int bank = 0; bank < 8; bank++) {
        for (int col = 0; col < 16; col++) {
            for (int pen = 0; pen < 16; pen++) {
                int idx = col * 16 + pen;
                uint8_t c_entry = (uint8_t)((bank << 5) | 0x10 | (char_lut[idx] & 0x0Fu));
                uint8_t s_entry = (uint8_t)((bank << 5) |        (spr_lut[idx]  & 0x0Fu));
                v->char_palette[bank][col][pen] = indirect[c_entry];
                v->spr_palette[bank][col][pen]  = indirect[s_entry];
            }
        }
    }
}

static void decode_tiles(MikieVideo *v, const uint8_t *gfx) {
    /* gfx_8x8x4_packed_msb: 512 tiles, 32 bytes each */
    for (int t = 0; t < 512; t++) {
        const uint8_t *src = &gfx[t * 32];
        for (int y = 0; y < 8; y++) {
            for (int xb = 0; xb < 4; xb++) {
                uint8_t byte = src[y * 4 + xb];
                v->tiles[t][y][xb * 2 + 0] = (uint8_t)(byte >> 4);
                v->tiles[t][y][xb * 2 + 1] = (uint8_t)(byte & 0x0Fu);
            }
        }
    }
}

static void decode_sprites(MikieVideo *v, const uint8_t *spr_rom) {
    /* MAME mikie.cpp:404-421 spritelayout: 2 banks at byte offsets 0 and 1 */
    static const int x_byte[16] = {
        32, 32, 32, 32,
        16, 16, 16, 16,
         0,  0,  0,  0,
        48, 48, 48, 48
    };
    static const int y_byte[16] = {
         0,  2,  4,  6,  8, 10, 12, 14,
        64, 66, 68, 70, 72, 74, 76, 78
    };

    for (int bank = 0; bank < 2; bank++) {
        for (int code = 0; code < 256; code++) {
            int base = bank + code * 128;
            for (int y = 0; y < 16; y++) {
                int yoff = y_byte[y];
                for (int x = 0; x < 16; x++) {
                    int addr0 = base + x_byte[x] + yoff;
                    uint8_t b01 = spr_rom[addr0];
                    uint8_t b23 = spr_rom[addr0 + 0x8000];
                    int hi_shift = 7 - (x & 3);
                    int lo_shift = 3 - (x & 3);
                    uint8_t p0 = (uint8_t)((b01 >> hi_shift) & 1u);
                    uint8_t p1 = (uint8_t)((b01 >> lo_shift) & 1u);
                    uint8_t p2 = (uint8_t)((b23 >> hi_shift) & 1u);
                    uint8_t p3 = (uint8_t)((b23 >> lo_shift) & 1u);
                    v->sprites[bank][code][y][x] = (uint8_t)((p0 << 3) | (p1 << 2) | (p2 << 1) | p3);
                }
            }
        }
    }
}

int mikie_video_load_roms(MikieVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    static uint8_t tile_rom[0x04000];
    static uint8_t spr_rom[0x10000];
    uint8_t proms[0x0500];

    if (!load_exact(rom_dir, "o11", tile_rom, sizeof(tile_rom)) ||
        !load_exact(rom_dir, "001", &spr_rom[0x0000], 0x4000) ||
        !load_exact(rom_dir, "003", &spr_rom[0x4000], 0x4000) ||
        !load_exact(rom_dir, "005", &spr_rom[0x8000], 0x4000) ||
        !load_exact(rom_dir, "007", &spr_rom[0xC000], 0x4000) ||
        !load_exact(rom_dir, "01i_d19.bin", &proms[0x000], 0x100) ||
        !load_exact(rom_dir, "03i_d21.bin", &proms[0x100], 0x100) ||
        !load_exact(rom_dir, "02i_d20.bin", &proms[0x200], 0x100) ||
        !load_exact(rom_dir, "12h_d22.bin", &proms[0x300], 0x100) ||
        !load_exact(rom_dir, "f09_d18.bin", &proms[0x400], 0x100)) {
        return 0;
    }

    decode_tiles(v, tile_rom);
    decode_sprites(v, spr_rom);
    build_palette(v, proms);
    return 1;
}

static void draw_tilemap_category(MikieVideo *v, const uint8_t *colorram,
                                  const uint8_t *videoram, int palbank,
                                  int flip, int category) {
    for (int idx = 0; idx < 1024; idx++) {
        uint8_t attr = colorram[idx];
        int cat = (attr & 0x10u) ? 1 : 0;
        if (cat != category) {
            continue;
        }
        int row   = idx >> 5;
        int col   = idx & 31;
        int code  = (int)videoram[idx] + ((int)(attr & 0x20u) << 3);
        int color = (int)(attr & 0x0Fu);
        int flipx = (attr & 0x40u) != 0u;
        int flipy = (attr & 0x80u) != 0u;

        int dst_col = flip ? (31 - col) : col;
        int dst_row = flip ? (31 - row) : row;
        if (flip) {
            flipx = !flipx;
            flipy = !flipy;
        }

        int base_x = dst_col * 8;
        int base_y = dst_row * 8;
        const uint32_t *pal = v->char_palette[palbank][color];

        for (int py = 0; py < 8; py++) {
            int y = base_y + py;
            if (y < 16 || y >= 240) {
                continue;
            }
            int src_y = flipy ? (7 - py) : py;
            const uint8_t *trow = v->tiles[code][src_y];
            uint32_t *dst = &v->native_fb[(y - 16) * MIKIE_NATIVE_W + base_x];
            for (int px = 0; px < 8; px++) {
                int src_x = flipx ? (7 - px) : px;
                dst[px] = pal[trow[src_x]];
            }
        }
    }
}

void mikie_video_render(MikieVideo *v, const uint8_t *mem, const MikieHW *hw) {
    const uint8_t *sram     = &mem[0x2800]; /* 0x2800..0x288F (144 bytes, 36 sprites) */
    const uint8_t *colorram = &mem[0x3800]; /* 0x3800..0x3BFF */
    const uint8_t *videoram = &mem[0x3C00]; /* 0x3C00..0x3FFF */
    int palbank = (int)(hw->state.palettebank & 0x07u);
    int flip    = (int)(hw->state.flip_screen & 0x01u);

    /* Pass 1: Background tiles (category 0) */
    for (int i = 0; i < MIKIE_NATIVE_W * MIKIE_NATIVE_H; i++) {
        v->native_fb[i] = 0xFF000000u;
    }
    draw_tilemap_category(v, colorram, videoram, palbank, flip, 0);

    /* Pass 2: Sprites (MAME mikie.cpp:229-252) */
    for (int offs = 0; offs < 0x90; offs += 4) {
        int bank  = (sram[offs + 2] & 0x40u) ? 1 : 0;
        int code  = (int)(sram[offs + 2] & 0x3Fu)
                  + ((int)(sram[offs + 2] & 0x80u) >> 1)
                  + ((int)(sram[offs + 0] & 0x40u) << 1);
        int color = (int)(sram[offs + 0] & 0x0Fu);
        int sx    = (int)sram[offs + 3];
        int sy    = 244 - (int)sram[offs + 1];
        int flipx = (~sram[offs + 0] & 0x10u) != 0u;
        int flipy = (sram[offs + 0] & 0x20u) != 0u;

        if (flip) {
            sy = 242 - sy;
            flipy = !flipy;
        }

        const uint32_t *pal = v->spr_palette[palbank][color];
        for (int py = 0; py < 16; py++) {
            int y = sy + py;
            if (y < 16 || y >= 240) {
                continue;
            }
            int src_y = flipy ? (15 - py) : py;
            const uint8_t *srow = v->sprites[bank][code][src_y];
            uint32_t *dst_row = &v->native_fb[(y - 16) * MIKIE_NATIVE_W];
            for (int px = 0; px < 16; px++) {
                int x = sx + px;
                if (x < 0 || x >= MIKIE_NATIVE_W) {
                    continue;
                }
                int src_x = flipx ? (15 - px) : px;
                uint8_t pen = srow[src_x];
                if (pen != 0u) {
                    dst_row[x] = pal[pen];
                }
            }
        }
    }

    /* Pass 3: Foreground tiles (category 1, drawn over sprites) */
    draw_tilemap_category(v, colorram, videoram, palbank, flip, 1);

    /* Pass 4: Rotate native 256x224 -> vertical ROT270 224x256 */
    for (int ny = 0; ny < MIKIE_NATIVE_H; ny++) {
        const uint32_t *src_row = &v->native_fb[ny * MIKIE_NATIVE_W];
        int out_x = ny;
        for (int nx = 0; nx < MIKIE_NATIVE_W; nx++) {
            int out_y = 255 - nx;
            v->fb[out_y * MIKIE_FB_W + out_x] = src_row[nx];
        }
    }
}

int mikie_video_save_ppm(const MikieVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }

    fprintf(fp, "P6\n%d %d\n255\n", MIKIE_FB_W, MIKIE_FB_H);
    uint8_t row_rgb[MIKIE_FB_W * 3];
    for (int y = 0; y < MIKIE_FB_H; y++) {
        const uint32_t *src = &v->fb[y * MIKIE_FB_W];
        for (int x = 0; x < MIKIE_FB_W; x++) {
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

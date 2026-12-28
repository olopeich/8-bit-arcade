#include "video.h"

#include <stdio.h>
#include <string.h>

static inline uint8_t read_bit_be(const uint8_t *base, int bit_off) {
    return (uint8_t)((base[bit_off >> 3] >> (7 - (bit_off & 7))) & 1u);
}

static void build_palette(PacmanVideo *v, const uint8_t *proms) {
    /* Exact compute_resistor_weights from MAME pacman_v.cpp:64-114 */
    const double r_val[3] = { 1000.0, 470.0, 220.0 };
    double g_r = 1.0 / r_val[0] + 1.0 / r_val[1] + 1.0 / r_val[2];
    double g_b = 1.0 / r_val[1] + 1.0 / r_val[2];

    double rw[3], gw[3], bw[2];
    for (int i = 0; i < 3; i++) {
        rw[i] = (1.0 / r_val[i]) / g_r * 255.0;
        gw[i] = (1.0 / r_val[i]) / g_r * 255.0;
    }
    for (int i = 0; i < 2; i++) {
        bw[i] = (1.0 / r_val[i + 1]) / g_b * 255.0;
    }

    for (int i = 0; i < 32; i++) {
        uint8_t p = proms[i];
        int r = (int)(((p & 1) ? rw[0] : 0.0) + ((p & 2) ? rw[1] : 0.0) + ((p & 4) ? rw[2] : 0.0) + 0.5);
        int g = (int)(((p & 8) ? gw[0] : 0.0) + ((p & 16) ? gw[1] : 0.0) + ((p & 32) ? gw[2] : 0.0) + 0.5);
        int b = (int)(((p & 64) ? bw[0] : 0.0) + ((p & 128) ? bw[1] : 0.0) + 0.5);
        if (r > 255) r = 255;
        if (g > 255) g = 255;
        if (b > 255) b = 255;
        v->palette[i] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }

    for (int i = 0; i < 256; i++) {
        v->clut[i] = proms[32 + i] & 0x0Fu;
    }
}

static void decode_tiles(PacmanVideo *v, const uint8_t *gfx_tiles) {
    /* MAME pacman gfx_layout (8x8, 2 bpp) */
    static const int xoff[8] = { 64, 65, 66, 67, 0, 1, 2, 3 };
    static const int yoff[8] = { 0, 8, 16, 24, 32, 40, 48, 56 };

    for (int t = 0; t < 256; t++) {
        const uint8_t *base = gfx_tiles + t * 16;
        for (int y = 0; y < 8; y++) {
            for (int x = 0; x < 8; x++) {
                int bo = xoff[x] + yoff[y];
                uint8_t msb = read_bit_be(base, bo + 0);
                uint8_t lsb = read_bit_be(base, bo + 4);
                v->tiles[t][y][x] = (uint8_t)((msb << 1) | lsb);
            }
        }
    }
}

static void decode_sprites(PacmanVideo *v, const uint8_t *gfx_spr) {
    /* MAME pacman spritelayout (16x16, 2 bpp) */
    static const int xoff[16] = {
        64, 65, 66, 67, 128, 129, 130, 131,
        192, 193, 194, 195, 0, 1, 2, 3
    };
    static const int yoff[16] = {
        0, 8, 16, 24, 32, 40, 48, 56,
        256, 264, 272, 280, 288, 296, 304, 312
    };

    for (int s = 0; s < 64; s++) {
        const uint8_t *base = gfx_spr + s * 64;
        for (int y = 0; y < 16; y++) {
            for (int x = 0; x < 16; x++) {
                int bo = xoff[x] + yoff[y];
                uint8_t msb = read_bit_be(base, bo + 0);
                uint8_t lsb = read_bit_be(base, bo + 4);
                v->sprites[s][y][x] = (uint8_t)((msb << 1) | lsb);
            }
        }
    }
}

void pacman_video_init(PacmanVideo *v, const uint8_t *gfx1, const uint8_t *proms) {
    memset(v, 0, sizeof(*v));
    decode_tiles(v, gfx1);
    decode_sprites(v, gfx1 + 0x1000);
    build_palette(v, proms);
}

static int load_file_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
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

int pacman_video_load_roms(PacmanVideo *v, const char *rom_dir) {
    uint8_t gfx1[0x2000];
    uint8_t proms[0x0120];

    if (!load_file_exact(rom_dir, "pacman.5e", &gfx1[0x0000], 0x1000) ||
        !load_file_exact(rom_dir, "pacman.5f", &gfx1[0x1000], 0x1000) ||
        !load_file_exact(rom_dir, "82s123.7f", &proms[0x0000], 0x0020) ||
        !load_file_exact(rom_dir, "82s126.4a", &proms[0x0020], 0x0100)) {
        return 0;
    }

    pacman_video_init(v, gfx1, proms);
    return 1;
}

static inline int pacman_scan_rows(int col, int row) {
    /* MAME pacman_v.cpp:170-178 */
    row += 2;
    col -= 2;
    if (col & 0x20) {
        return (row + ((col & 0x1F) << 5)) & 0x3FF;
    }
    return (col + (row << 5)) & 0x3FF;
}

static void draw_sprite_instance(PacmanVideo *v, const uint8_t sdata[16][16],
                                 int sx, int sy, int fx, int fy, int color) {
    int cbase = (color & 0x3F) << 2;
    for (int py = 0; py < 16; py++) {
        int dy = sy + py;
        if (dy < 0 || dy >= PACMAN_NATIVE_H) continue;
        int src_y = fy ? (15 - py) : py;
        const uint8_t *srow = sdata[src_y];
        uint32_t *dst_row = &v->native_fb[dy * PACMAN_NATIVE_W];

        for (int px = 0; px < 16; px++) {
            int dx = sx + px;
            if (dx < 16 || dx >= 272) continue; /* spriteclip 2*8..34*8-1 */
            int src_x = fx ? (15 - px) : px;
            uint8_t pen = srow[src_x];
            uint8_t ci = v->clut[cbase | pen];
            if (ci != 0u) { /* transpen_mask(..., 0) */
                dst_row[dx] = v->palette[ci];
            }
        }
    }
}

void pacman_video_render_frame(PacmanVideo *v, const Z80CPU *cpu, const PacmanHW *hw) {
    const uint8_t *vram = &cpu->mem[0x4000];
    const uint8_t *cram = &cpu->mem[0x4400];
    const uint8_t *sram = &cpu->mem[0x4FF0];
    const uint8_t *sram2 = hw->spriteram2;
    const int flip = hw->flipscreen & 1;

    /* 1. Render 36x28 background tilemap */
    for (int row = 0; row < 28; row++) {
        for (int col = 0; col < 36; col++) {
            int mrow = flip ? (27 - row) : row;
            int mcol = flip ? (35 - col) : col;
            int idx = pacman_scan_rows(mcol, mrow);
            int code = vram[idx];
            int attr = cram[idx] & 0x1F;
            int cbase = attr << 2;

            for (int py = 0; py < 8; py++) {
                int sy = row * 8 + py;
                int src_y = flip ? (7 - py) : py;
                const uint8_t *trow = v->tiles[code][src_y];
                uint32_t *dst = &v->native_fb[sy * PACMAN_NATIVE_W + col * 8];
                for (int px = 0; px < 8; px++) {
                    int src_x = flip ? (7 - px) : px;
                    uint8_t ci = v->clut[cbase | trow[src_x]];
                    dst[px] = v->palette[ci];
                }
            }
        }
    }

    /* 2. Render sprites (offs 14 down to 0, m_xoffsethack = 1 for offs <= 4 per pacman_v.cpp:205,342) */
    for (int offs = 14; offs >= 0; offs -= 2) {
        int sx = 272 - (int)sram2[offs + 1];
        int sy = (int)sram2[offs] - 31 + ((offs <= 4) ? 1 : 0);
        int fx = sram[offs] & 1;
        int fy = (sram[offs] & 2) != 0;
        int code = (sram[offs] >> 2) & 0x3F;
        int color = sram[offs + 1] & 0x1F;

        draw_sprite_instance(v, v->sprites[code], sx, sy, fx, fy, color);
        draw_sprite_instance(v, v->sprites[code], sx - 256, sy, fx, fy, color);
    }

    /* 3. Rotate native 288x224 -> ROT90 portrait 224x288 */
    for (int ny = 0; ny < PACMAN_NATIVE_H; ny++) {
        const uint32_t *src_row = &v->native_fb[ny * PACMAN_NATIVE_W];
        int out_x = 223 - ny;
        for (int nx = 0; nx < PACMAN_NATIVE_W; nx++) {
            int out_y = nx;
            v->fb[out_y * PACMAN_FB_W + out_x] = src_row[nx];
        }
    }
}

int pacman_video_save_ppm(const PacmanVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }

    fprintf(fp, "P6\n%d %d\n255\n", PACMAN_FB_W, PACMAN_FB_H);
    uint8_t row_rgb[PACMAN_FB_W * 3];
    for (int y = 0; y < PACMAN_FB_H; y++) {
        const uint32_t *src = &v->fb[y * PACMAN_FB_W];
        for (int x = 0; x < PACMAN_FB_W; x++) {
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

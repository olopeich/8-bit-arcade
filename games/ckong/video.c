#include "video.h"

#include <stdio.h>
#include <string.h>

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

static void build_palette(CkongVideo *v, const uint8_t *proms) {
    /* MAME cclimber_palette (cclimber.cpp:623-659) */
    const double wr0 = 1.0 / 1000.0;
    const double wr1 = 1.0 / 470.0;
    const double wr2 = 1.0 / 220.0;
    const double sum_rg = wr0 + wr1 + wr2;

    const double wb0 = 1.0 / 470.0;
    const double wb1 = 1.0 / 220.0;
    const double sum_b = wb0 + wb1;

    for (int i = 0; i < 96; i++) {
        uint8_t p = proms[i];
        double r = (double)((p & 1u) ? wr0 : 0.0) +
                   (double)((p & 2u) ? wr1 : 0.0) +
                   (double)((p & 4u) ? wr2 : 0.0);
        double g = (double)((p & 8u)  ? wr0 : 0.0) +
                   (double)((p & 16u) ? wr1 : 0.0) +
                   (double)((p & 32u) ? wr2 : 0.0);
        double b = (double)((p & 64u)  ? wb0 : 0.0) +
                   (double)((p & 128u) ? wb1 : 0.0);

        int ri = (int)((r / sum_rg) * 255.0 + 0.5);
        int gi = (int)((g / sum_rg) * 255.0 + 0.5);
        int bi = (int)((b / sum_b)  * 255.0 + 0.5);
        if (ri > 255) ri = 255;
        if (gi > 255) gi = 255;
        if (bi > 255) bi = 255;

        v->palette[i] = 0xFF000000u | ((uint32_t)ri << 16) | ((uint32_t)gi << 8) | (uint32_t)bi;
    }
}

static void decode_gfx(CkongVideo *v, const uint8_t *tile_rom, const uint8_t *bs_rom) {
    /* MAME cclimber_charlayout:
     *   8x8, 1024 chars, 2bpp, planeoffset = { 0, RGN_FRAC(1,2) }
     *   Plane 0 (offset 0x0000) = MSB (bit 1), Plane 1 (offset 0x2000) = LSB (bit 0)
     */
    for (int t = 0; t < 1024; t++) {
        for (int y = 0; y < 8; y++) {
            uint8_t hi = tile_rom[0x0000 + t * 8 + y];
            uint8_t lo = tile_rom[0x2000 + t * 8 + y];
            for (int x = 0; x < 8; x++) {
                int shift = 7 - x;
                v->tiles[t][y][x] = (uint8_t)((((hi >> shift) & 1u) << 1) | ((lo >> shift) & 1u));
            }
        }
    }

    /* MAME cclimber_spritelayout:
     *   16x16, 256 sprites, 2bpp, charincrement = 32*8 (32 bytes)
     *   Top-left:     yoffset = 0..7,   xoffset = 0..7
     *   Top-right:    yoffset = 0..7,   xoffset = 8*8 + 0..7  (bytes +8..+15)
     *   Bottom-left:  yoffset = 16*8+., xoffset = 0..7        (bytes +16..+23)
     *   Bottom-right: yoffset = 16*8+., xoffset = 8*8 + 0..7  (bytes +24..+31)
     */
    for (int s = 0; s < 256; s++) {
        int base = s * 32;
        for (int y = 0; y < 16; y++) {
            int ybyte = (y < 8) ? y : (16 + (y - 8));
            uint8_t hi_l = tile_rom[0x0000 + base + ybyte];
            uint8_t lo_l = tile_rom[0x2000 + base + ybyte];
            uint8_t hi_r = tile_rom[0x0000 + base + ybyte + 8];
            uint8_t lo_r = tile_rom[0x2000 + base + ybyte + 8];
            for (int x = 0; x < 8; x++) {
                int shift = 7 - x;
                v->sprites[s][y][x]     = (uint8_t)((((hi_l >> shift) & 1u) << 1) | ((lo_l >> shift) & 1u));
                v->sprites[s][y][x + 8] = (uint8_t)((((hi_r >> shift) & 1u) << 1) | ((lo_r >> shift) & 1u));
            }
        }
    }

    /* Big sprite tiles: 8x8, 256 tiles, 2bpp from 4 KB region (0x0000 MSB, 0x0800 LSB) */
    for (int t = 0; t < 256; t++) {
        for (int y = 0; y < 8; y++) {
            uint8_t hi = bs_rom[0x0000 + t * 8 + y];
            uint8_t lo = bs_rom[0x0800 + t * 8 + y];
            for (int x = 0; x < 8; x++) {
                int shift = 7 - x;
                v->bs_tiles[t][y][x] = (uint8_t)((((hi >> shift) & 1u) << 1) | ((lo >> shift) & 1u));
            }
        }
    }
}

int ckong_video_load_roms(CkongVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    uint8_t tile_rom[0x4000];
    uint8_t bs_rom[0x1000];
    uint8_t proms[0x0060];

    if (!load_file_exact(rom_dir, "falcon6",  &tile_rom[0x0000], 0x1000) ||
        !load_file_exact(rom_dir, "falcon5",  &tile_rom[0x1000], 0x1000) ||
        !load_file_exact(rom_dir, "falcon4",  &tile_rom[0x2000], 0x1000) ||
        !load_file_exact(rom_dir, "falcon3",  &tile_rom[0x3000], 0x1000) ||
        !load_file_exact(rom_dir, "falcon2",  &bs_rom[0x0000],   0x0800) ||
        !load_file_exact(rom_dir, "falcon1",  &bs_rom[0x0800],   0x0800) ||
        !load_file_exact(rom_dir, "ck6v.bin", &proms[0x0000],    0x0020) ||
        !load_file_exact(rom_dir, "ck6u.bin", &proms[0x0020],    0x0020) ||
        !load_file_exact(rom_dir, "ck6t.bin", &proms[0x0040],    0x0020)) {
        return 0;
    }

    decode_gfx(v, tile_rom, bs_rom);
    build_palette(v, proms);
    return 1;
}

static void draw_playfield(CkongVideo *v, const Z80CPU *cpu, const CkongHW *hw) {
    const uint8_t *vram = &cpu->mem[0x9000];
    const uint8_t *cram = &cpu->mem[0x9C00];
    const uint8_t *col_scroll = &cpu->mem[0x9800];

    for (int sy = CKONG_VIS_Y0; sy < CKONG_VIS_Y1; sy++) {
        int row_base = hw->flip_y ? (255 - sy) : sy;
        for (int sx = 0; sx < 256; sx++) {
            int tx_world = hw->flip_x ? (255 - sx) : sx;
            int col = (tx_world >> 3) & 31;
            int scroll_y = col_scroll[col];
            int ty_world = (row_base + scroll_y) & 255;
            int row = (ty_world >> 3) & 31;

            int tile_idx = row * 32 + col;
            uint8_t attr = cram[tile_idx];
            int flags = (attr >> 6) & 3; /* TILE_FLIPYX: bit0=flipx, bit1=flipy */
            if (flags & 2) {
                tile_idx ^= 0x20;
                attr = cram[tile_idx];
            }

            int code = (((int)(attr & 0x10u)) << 5) |
                       (((int)(attr & 0x20u)) << 3) |
                       (int)vram[tile_idx];
            int color = (int)(attr & 0x0Fu);

            int px = tx_world & 7;
            int py = ty_world & 7;
            if (flags & 1) px = 7 - px;
            if (flags & 2) py = 7 - py;

            uint8_t pen = v->tiles[code & 1023][py][px];
            if (pen != 0u) {
                v->native_idx[sy * 256 + sx] = (uint8_t)(color * 4 + pen);
            }
        }
    }
}

static void draw_bigsprite(CkongVideo *v, const Z80CPU *cpu, const CkongHW *hw) {
    const uint8_t *bs_ram = &cpu->mem[0x8800];
    const uint8_t *bs_ctrl = &cpu->mem[0x98DC];

    uint8_t scroll_x = (uint8_t)(bs_ctrl[3] - 8u);
    uint8_t scroll_y = bs_ctrl[2];
    int bs_flip_x = (bs_ctrl[1] & 0x10u) ? 1 : 0;
    int bs_flip_y = (bs_ctrl[1] & 0x20u) ? 1 : 0;

    if (bs_flip_x) scroll_x = (uint8_t)(0x80u - scroll_x);
    if (bs_flip_y) scroll_y = (uint8_t)(0x80u - scroll_y);

    int eff_flip_x = bs_flip_x;
    int eff_flip_y = (hw->flip_y ^ bs_flip_y) ? 1 : 0;
    int code_hi = ((int)(bs_ctrl[1] & 0x08u)) << 5;
    int color = (int)(bs_ctrl[1] & 0x07u);

    for (int sy = CKONG_VIS_Y0; sy < CKONG_VIS_Y1; sy++) {
        int my = ((eff_flip_y ? (255 - sy) : sy) + (int)scroll_y) & 255;
        int row = (my >> 3) & 31;
        if ((row & 0x10) == 0) continue; /* only lower-right quadrant visible */

        for (int sx = 0; sx < 256; sx++) {
            int mx = ((eff_flip_x ? (255 - sx) : sx) + (int)scroll_x) & 255;
            int col = (mx >> 3) & 31;
            if ((col & 0x10) == 0) continue; /* only lower-right quadrant visible */

            int bs_idx = ((row & 0x0F) << 4) | (col & 0x0F);
            int code = code_hi | (int)bs_ram[bs_idx];
            int px = mx & 7;
            int py = my & 7;

            uint8_t pen = v->bs_tiles[code & 255][py][px];
            if (pen != 0u) {
                v->native_idx[sy * 256 + sx] = (uint8_t)(64 + color * 4 + pen);
            }
        }
    }
}

static void draw_sprites(CkongVideo *v, const Z80CPU *cpu, const CkongHW *hw) {
    const uint8_t *spr = &cpu->mem[0x9880];

    /* MAME cclimber_draw_sprites (cclimber.cpp:1102-1137) */
    for (int offs = 0x1C; offs >= 0; offs -= 4) {
        int x = (int)spr[offs + 3] + 1;
        int y = 240 - (int)spr[offs + 2];
        int code = (((int)(spr[offs + 1] & 0x10u)) << 3) |
                   (((int)(spr[offs + 1] & 0x20u)) << 1) |
                   (int)(spr[offs + 0] & 0x3Fu);
        int color = (int)(spr[offs + 1] & 0x0Fu);
        int flipx = (spr[offs + 0] & 0x40u) ? 1 : 0;
        int flipy = (spr[offs + 0] & 0x80u) ? 1 : 0;

        if (hw->flip_x) {
            x = 242 - x;
            flipx = !flipx;
        }
        if (hw->flip_y) {
            y = 240 - y;
            flipy = !flipy;
        }

        for (int py = 0; py < 16; py++) {
            int sy = y + py;
            if (sy < CKONG_VIS_Y0 || sy >= CKONG_VIS_Y1) continue;
            int src_y = flipy ? (15 - py) : py;
            for (int px = 0; px < 16; px++) {
                int sx = x + px;
                if (sx < 0 || sx >= 256) continue;
                int src_x = flipx ? (15 - px) : px;
                uint8_t pen = v->sprites[code & 255][src_y][src_x];
                if (pen != 0u) {
                    v->native_idx[sy * 256 + sx] = (uint8_t)(color * 4 + pen);
                }
            }
        }
    }
}

void ckong_video_render_frame(CkongVideo *v, const Z80CPU *cpu, const CkongHW *hw) {
    memset(v->native_idx, 0, sizeof(v->native_idx));
    draw_playfield(v, cpu, hw);

    if (cpu->mem[0x98DC] & 0x01u) {
        draw_bigsprite(v, cpu, hw);
        draw_sprites(v, cpu, hw);
    } else {
        draw_sprites(v, cpu, hw);
        draw_bigsprite(v, cpu, hw);
    }

    /* Rotate ROT270 (256x224 visible -> 224x256 portrait, matching dkong) */
    for (int sy = CKONG_VIS_Y0; sy < CKONG_VIS_Y1; sy++) {
        int dst_x = sy - CKONG_VIS_Y0;
        for (int sx = 0; sx < 256; sx++) {
            int dst_y = 255 - sx;
            uint8_t idx = v->native_idx[sy * 256 + sx];
            v->fb[dst_y * CKONG_FB_W + dst_x] = v->palette[idx < 96 ? idx : 0];
        }
    }
}

int ckong_video_save_ppm(const CkongVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }

    fprintf(fp, "P6\n%d %d\n255\n", CKONG_FB_W, CKONG_FB_H);
    uint8_t row_rgb[CKONG_FB_W * 3];
    for (int y = 0; y < CKONG_FB_H; y++) {
        const uint32_t *src = &v->fb[y * CKONG_FB_W];
        for (int x = 0; x < CKONG_FB_W; x++) {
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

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

static void build_palette(BagmanVideo *v, const uint8_t *proms) {
    /* MAME bagman_palette (bagman_v.cpp):
     *   RG: { 1000, 470, 220 } ohm with 470 ohm pulldown
     *   B : { 470, 220 } ohm with 470 ohm pulldown
     */
    const double g0 = 1.0 / 1000.0;
    const double g1 = 1.0 / 470.0;
    const double g2 = 1.0 / 220.0;
    const double sum_rg = g0 + g1 + g2;
    const double sum_b  = g1 + g2;

    for (int i = 0; i < 64; i++) {
        uint8_t p = proms[i];
        double r = ((p & 0x01u) ? g0 : 0.0) +
                   ((p & 0x02u) ? g1 : 0.0) +
                   ((p & 0x04u) ? g2 : 0.0);
        double g = ((p & 0x08u) ? g0 : 0.0) +
                   ((p & 0x10u) ? g1 : 0.0) +
                   ((p & 0x20u) ? g2 : 0.0);
        double b = ((p & 0x40u) ? g1 : 0.0) +
                   ((p & 0x80u) ? g2 : 0.0);

        int ri = (int)((r / sum_rg) * 255.0 + 0.5);
        int gi = (int)((g / sum_rg) * 255.0 + 0.5);
        int bi = (int)((b / sum_b)  * 255.0 + 0.5);
        if (ri > 255) ri = 255;
        if (gi > 255) gi = 255;
        if (bi > 255) bi = 255;

        v->palette[i] = 0xFF000000u | ((uint32_t)ri << 16) | ((uint32_t)gi << 8) | (uint32_t)bi;
    }
}

static void decode_char_bank(uint8_t out[512][8][8], const uint8_t *rom) {
    /* MAME charlayout: 8x8, 512 chars, 2bpp, planeoffset = { 0, 512*8*8 (0x1000 bytes) } */
    for (int t = 0; t < 512; t++) {
        for (int y = 0; y < 8; y++) {
            uint8_t hi = rom[0x0000 + t * 8 + y];
            uint8_t lo = rom[0x1000 + t * 8 + y];
            for (int x = 0; x < 8; x++) {
                int shift = 7 - x;
                out[t][y][x] = (uint8_t)((((hi >> shift) & 1u) << 1) | ((lo >> shift) & 1u));
            }
        }
    }
}

static void decode_sprites(uint8_t out[128][16][16], const uint8_t *rom) {
    /* MAME spritelayout: 16x16, 128 sprites, 2bpp, planeoffset = { 0, 0x1000 bytes } */
    for (int s = 0; s < 128; s++) {
        int base = s * 32;
        for (int y = 0; y < 16; y++) {
            int ybyte = (y < 8) ? y : (16 + (y - 8));
            uint8_t hi_l = rom[0x0000 + base + ybyte];
            uint8_t lo_l = rom[0x1000 + base + ybyte];
            uint8_t hi_r = rom[0x0000 + base + ybyte + 8];
            uint8_t lo_r = rom[0x1000 + base + ybyte + 8];
            for (int x = 0; x < 8; x++) {
                int shift = 7 - x;
                out[s][y][x]     = (uint8_t)((((hi_l >> shift) & 1u) << 1) | ((lo_l >> shift) & 1u));
                out[s][y][x + 8] = (uint8_t)((((hi_r >> shift) & 1u) << 1) | ((lo_r >> shift) & 1u));
            }
        }
    }
}

int bagman_video_load_roms(BagmanVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    uint8_t gfx1[0x2000];
    uint8_t gfx2[0x2000];
    uint8_t proms[0x0040];

    if (!load_file_exact(rom_dir, "e1_b02.bin",  &gfx1[0x0000],  0x1000) ||
        !load_file_exact(rom_dir, "j1_b04.bin",  &gfx1[0x1000],  0x1000) ||
        !load_file_exact(rom_dir, "c1_b01.bin",  &gfx2[0x0000],  0x1000) ||
        !load_file_exact(rom_dir, "f1_b03s.bin", &gfx2[0x1000],  0x1000) ||
        !load_file_exact(rom_dir, "p3.bin",      &proms[0x0000], 0x0020) ||
        !load_file_exact(rom_dir, "r3.bin",      &proms[0x0020], 0x0020)) {
        return 0;
    }

    decode_char_bank(v->tiles[0], gfx1);
    decode_char_bank(v->tiles[1], gfx2);
    decode_sprites(v->sprites, gfx1);
    build_palette(v, proms);
    return 1;
}

static void draw_tilemap(BagmanVideo *v, const Z80CPU *cpu, const BagmanHW *hw) {
    const uint8_t *vram = &cpu->mem[0x9000];
    const uint8_t *cram = &cpu->mem[0x9800];

    for (int sy = BAGMAN_VIS_Y0; sy < BAGMAN_VIS_Y1; sy++) {
        int ty_world = hw->flip_y ? (255 - sy) : sy;
        int row = (ty_world >> 3) & 31;
        int py = ty_world & 7;
        for (int sx = 0; sx < 256; sx++) {
            int tx_world = hw->flip_x ? (255 - sx) : sx;
            int col = (tx_world >> 3) & 31;
            int px = tx_world & 7;

            int idx = row * 32 + col;
            uint8_t attr = cram[idx];
            int bank = (attr & 0x10u) ? 1 : 0;
            int code = ((int)vram[idx] + 8 * (int)(attr & 0x20u)) & 511;
            int color = (int)(attr & 0x0Fu);

            uint8_t pen = v->tiles[bank][code][py][px];
            v->native_idx[sy * 256 + sx] = (uint8_t)((color * 4 + pen) & 63);
        }
    }
}

static void draw_sprites(BagmanVideo *v, const Z80CPU *cpu, const BagmanHW *hw) {
    const uint8_t *spr = &cpu->mem[0x9800];

    /* MAME bagman_state::draw_sprites (bagman_v.cpp) */
    for (int offs = 0x1C; offs >= 0; offs -= 4) {
        if (!spr[offs + 2] || !spr[offs + 3]) {
            continue;
        }
        int sx = (int)spr[offs + 3];
        int sy = 256 - (int)spr[offs + 2] - 16;
        int flipx = (spr[offs] & 0x40u) ? 1 : 0;
        int flipy = (spr[offs] & 0x80u) ? 1 : 0;

        if (hw->flip_x) {
            sx = 256 - sx - 15;
            flipx = !flipx;
        }
        if (hw->flip_y) {
            sy = 255 - sy - 15;
            flipy = !flipy;
        }

        int code = ((int)(spr[offs] & 0x3Fu) + 2 * (int)(spr[offs + 1] & 0x20u)) & 127;
        int color = (int)(spr[offs + 1] & 0x1Fu);

        for (int py = 0; py < 16; py++) {
            int dy = sy + py;
            if (dy < BAGMAN_VIS_Y0 || dy >= BAGMAN_VIS_Y1) {
                continue;
            }
            int src_y = flipy ? (15 - py) : py;
            for (int px = 0; px < 16; px++) {
                int dx = sx + px;
                if (dx < 0 || dx >= 256) {
                    continue;
                }
                int src_x = flipx ? (15 - px) : px;
                uint8_t pen = v->sprites[code][src_y][src_x];
                if (pen != 0u) {
                    v->native_idx[dy * 256 + dx] = (uint8_t)((color * 4 + pen) & 63);
                }
            }
        }
    }
}

void bagman_video_render_frame(BagmanVideo *v, const Z80CPU *cpu, const BagmanHW *hw) {
    memset(v->native_idx, 0, sizeof(v->native_idx));
    draw_tilemap(v, cpu, hw);
    draw_sprites(v, cpu, hw);

    /* Rotate ROT270 (256x224 visible -> 224x256 portrait) */
    for (int sy = BAGMAN_VIS_Y0; sy < BAGMAN_VIS_Y1; sy++) {
        int dst_x = sy - BAGMAN_VIS_Y0;
        for (int sx = 0; sx < 256; sx++) {
            int dst_y = 255 - sx;
            uint8_t idx = v->native_idx[sy * 256 + sx];
            v->fb[dst_y * BAGMAN_FB_W + dst_x] = v->palette[idx & 63u];
        }
    }
}

int bagman_video_save_ppm(const BagmanVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }

    fprintf(fp, "P6\n%d %d\n255\n", BAGMAN_FB_W, BAGMAN_FB_H);
    uint8_t row_rgb[BAGMAN_FB_W * 3];
    for (int y = 0; y < BAGMAN_FB_H; y++) {
        const uint32_t *src = &v->fb[y * BAGMAN_FB_W];
        for (int x = 0; x < BAGMAN_FB_W; x++) {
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

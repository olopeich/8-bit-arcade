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

static void build_palette(IronhorsVideo *v, const uint8_t *proms) {
    /* MAME ironhors.cpp:171-224:
     *   resistances = {2000, 1000, 470, 220}, pulldown = 1000
     *   0x000: R, 0x100: G, 0x200: B, 0x300: char LUT, 0x400: sprite LUT
     */
    static const int resistances[4] = { 2000, 1000, 470, 220 };
    double weights[4];
    compute_weights(resistances, 1000.0, weights);

    uint32_t indirect[256];
    for (int i = 0; i < 256; i++) {
        int r = combine_res_weights(weights, (uint8_t)(proms[i | 0x000] & 0x0Fu));
        int g = combine_res_weights(weights, (uint8_t)(proms[i | 0x100] & 0x0Fu));
        int b = combine_res_weights(weights, (uint8_t)(proms[i | 0x200] & 0x0Fu));
        indirect[i] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }

    const uint8_t *char_lut = &proms[0x300];
    const uint8_t *spr_lut  = &proms[0x400];

    for (int bank = 0; bank < 8; bank++) {
        for (int col = 0; col < 16; col++) {
            for (int pen = 0; pen < 16; pen++) {
                int idx = col * 16 + pen;
                uint8_t c_entry = (uint8_t)((bank << 5) | 0x10 | (char_lut[idx] & 0x0Fu));
                uint8_t s_entry = (uint8_t)((bank << 5) | (spr_lut[idx] & 0x0Fu));
                v->char_palette[bank][col][pen] = indirect[c_entry];
                v->spr_palette[bank][col][pen]  = indirect[s_entry];
            }
        }
    }
}

static void decode_tiles(IronhorsVideo *v, const uint8_t *gfx) {
    /* gfx_8x8x4_packed_msb: 4096 tiles, 32 bytes each */
    for (int t = 0; t < 4096; t++) {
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

int ironhors_video_load_roms(IronhorsVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    static uint8_t h06[0x8000], h05[0x8000], h07[0x8000], h04[0x8000];
    static uint8_t gfx[0x20000];
    uint8_t proms[0x0500];

    if (!load_exact(rom_dir, "08f_h06.bin", h06, sizeof(h06)) ||
        !load_exact(rom_dir, "07f_h05.bin", h05, sizeof(h05)) ||
        !load_exact(rom_dir, "09f_h07.bin", h07, sizeof(h07)) ||
        !load_exact(rom_dir, "06f_h04.bin", h04, sizeof(h04)) ||
        !load_exact(rom_dir, "03f_h08.bin", &proms[0x000], 0x100) ||
        !load_exact(rom_dir, "04f_h09.bin", &proms[0x100], 0x100) ||
        !load_exact(rom_dir, "05f_h10.bin", &proms[0x200], 0x100) ||
        !load_exact(rom_dir, "10f_h12.bin", &proms[0x300], 0x100) ||
        !load_exact(rom_dir, "10f_h11.bin", &proms[0x400], 0x100)) {
        return 0;
    }

    /* ROM_LOAD16_BYTE interleaving (ironhors.cpp:945-948) */
    for (int i = 0; i < 0x8000; i++) {
        gfx[0x00000 + i * 2 + 0] = h06[i];
        gfx[0x00000 + i * 2 + 1] = h05[i];
        gfx[0x10000 + i * 2 + 0] = h07[i];
        gfx[0x10000 + i * 2 + 1] = h04[i];
    }

    decode_tiles(v, gfx);
    build_palette(v, proms);
    return 1;
}

static inline void draw_sprite_8x8(IronhorsVideo *v, int code, int col, int bank,
                                   int sx, int sy, int flipx, int flipy) {
    code &= 4095;
    const uint32_t *pal = v->spr_palette[bank][col];
    for (int py = 0; py < 8; py++) {
        int y = sy + py;
        if (y < 16 || y >= 240) {
            continue;
        }
        int src_y = flipy ? (7 - py) : py;
        uint32_t *row_fb = &v->fb[(y - 16) * IRONHORS_FB_W];
        for (int px = 0; px < 8; px++) {
            int x = sx + px;
            if (x < 8 || x >= 248) {
                continue;
            }
            int src_x = flipx ? (7 - px) : px;
            uint8_t pen = v->tiles[code][src_y][src_x];
            if (pen != 0u) {
                row_fb[x - 8] = pal[pen];
            }
        }
    }
}

void ironhors_video_render(IronhorsVideo *v, const uint8_t *mem, const IronhorsHW *hw) {
    const uint8_t *cram = &mem[0x2000];
    const uint8_t *vram = &mem[0x2400];
    const uint8_t *scroll = &mem[0x0020];
    int pbank = (int)(hw->state.palettebank & 7u);
    int cbank = (int)(hw->state.charbank & 3u);
    int flip = hw->state.flip_screen ? 1 : 0;

    /* Pass 1: 32x32 background tilemap with per-row horizontal scroll (visarea x=8..247, y=16..239) */
    for (int dy = 0; dy < IRONHORS_FB_H; dy++) {
        int y = dy + 16;
        int ty = flip ? (255 - y) : y;
        int row = (ty >> 3) & 31;
        int py = ty & 7;
        int scx = (int)scroll[row];
        uint32_t *dst = &v->fb[dy * IRONHORS_FB_W];

        for (int dx = 0; dx < IRONHORS_FB_W; dx++) {
            int x = dx + 8;
            int tx = (flip ? (255 - x + scx) : (x + scx)) & 255;
            int col_idx = (tx >> 3) & 31;
            int px = tx & 7;

            int idx = row * 32 + col_idx;
            uint8_t attr = cram[idx];
            int code = ((int)vram[idx] + ((int)(attr & 0x40u) << 2) +
                        ((int)(attr & 0x20u) << 4) + (cbank << 10)) & 4095;
            int color = (int)(attr & 0x0Fu);
            int fx = (attr & 0x10u) != 0u;
            int fy = (attr & 0x20u) != 0u;

            int src_x = fx ? (7 - px) : px;
            int src_y = fy ? (7 - py) : py;
            uint8_t pen = v->tiles[code][src_y][src_x];
            dst[dx] = v->char_palette[pbank][color][pen];
        }
    }

    /* Pass 2: 51 sprites (5 bytes each) from active spriteram bank (ironhors.cpp:297-377) */
    const uint8_t *sr = hw->state.spriterambank ? &mem[0x3800] : &mem[0x3000];
    for (int offs = 0; offs < 255; offs += 5) {
        int sx = (int)sr[offs + 3];
        int sy = (int)sr[offs + 2];
        int flipx = (sr[offs + 4] & 0x20u) ? 1 : 0;
        int flipy = (sr[offs + 4] & 0x40u) ? 1 : 0;
        int code = ((int)sr[offs] << 2) + ((int)(sr[offs + 1] & 0x03u) << 10) + ((int)(sr[offs + 1] & 0x0Cu) >> 2);
        int color = (int)((sr[offs + 1] >> 4) & 0x0Fu);

        if (flip) {
            sx = 240 - sx;
            sy = 240 - sy;
            flipx = !flipx;
            flipy = !flipy;
        }

        switch (sr[offs + 4] & 0x0Cu) {
            case 0x00: { /* 16x16 (2x2 8x8 tiles matching ironhors_spritelayout) */
                int base = code & ~3;
                int c00 = base + (flipy ? 2 : 0) + (flipx ? 1 : 0);
                int c01 = base + (flipy ? 2 : 0) + (flipx ? 0 : 1);
                int c10 = base + (flipy ? 0 : 2) + (flipx ? 1 : 0);
                int c11 = base + (flipy ? 0 : 2) + (flipx ? 0 : 1);
                draw_sprite_8x8(v, c00, color, pbank, sx,     sy,     flipx, flipy);
                draw_sprite_8x8(v, c01, color, pbank, sx + 8, sy,     flipx, flipy);
                draw_sprite_8x8(v, c10, color, pbank, sx,     sy + 8, flipx, flipy);
                draw_sprite_8x8(v, c11, color, pbank, sx + 8, sy + 8, flipx, flipy);
                break;
            }
            case 0x04: { /* 16x8 */
                if (flip) sy += 8;
                draw_sprite_8x8(v, code & ~1, color, pbank, flipx ? (sx + 8) : sx, sy, flipx, flipy);
                draw_sprite_8x8(v, code | 1,  color, pbank, flipx ? sx : (sx + 8), sy, flipx, flipy);
                break;
            }
            case 0x08: { /* 8x16 */
                draw_sprite_8x8(v, code & ~2, color, pbank, sx, flipy ? (sy + 8) : sy, flipx, flipy);
                draw_sprite_8x8(v, code | 2,  color, pbank, sx, flipy ? sy : (sy + 8), flipx, flipy);
                break;
            }
            case 0x0C: { /* 8x8 */
                draw_sprite_8x8(v, code, color, pbank, sx, sy, flipx, flipy);
                break;
            }
        }
    }
}

int ironhors_video_save_ppm(const IronhorsVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }

    fprintf(fp, "P6\n%d %d\n255\n", IRONHORS_FB_W, IRONHORS_FB_H);
    uint8_t row_rgb[IRONHORS_FB_W * 3];
    for (int y = 0; y < IRONHORS_FB_H; y++) {
        const uint32_t *src = &v->fb[y * IRONHORS_FB_W];
        for (int x = 0; x < IRONHORS_FB_W; x++) {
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

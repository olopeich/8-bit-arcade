#include "video.h"

#include <stdio.h>
#include <string.h>

/* Clean-room Shao-lin's Road (Konami GX477) video renderer (BSD-3-Clause).
 * Reference specification: MAME src/mame/konami/shaolins.cpp.
 */

static inline uint8_t readbit(const uint8_t *src, uint32_t bitnum) {
    return (uint8_t)((src[bitnum >> 3] >> (7u - (bitnum & 7u))) & 1u);
}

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

static void build_palette(ShaolinsVideo *v, const uint8_t *proms) {
    /* MAME shaolins.cpp:176-226:
     *   resistances = {2200, 1000, 470, 220}, pulldown = 470
     *   0x000: R (a12), 0x100: G (a13), 0x200: B (a14)
     *   0x300: char LUT (b8), 0x400: sprite LUT (f16)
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

    for (int col = 0; col < 16; col++) {
        for (int pen = 0; pen < 16; pen++) {
            int idx = col * 16 + pen;
            v->spr_trans[col][pen] = ((spr_lut[idx] & 0x0Fu) == 0u) ? 1u : 0u;
            for (int bank = 0; bank < 8; bank++) {
                uint8_t c_entry = (uint8_t)((bank << 5) | 0x10u | (char_lut[idx] & 0x0Fu));
                uint8_t s_entry = (uint8_t)((bank << 5) |         (spr_lut[idx]  & 0x0Fu));
                v->char_palette[bank][col][pen] = indirect[c_entry];
                v->spr_palette[bank][col][pen]  = indirect[s_entry];
            }
        }
    }
}

static void decode_tiles(ShaolinsVideo *v, const uint8_t *src) {
    /* MAME shaolins.cpp:454-462 charlayout (4-bpp 8x8, 512 tiles) */
    static const uint32_t planeoff[4] = { 512u*16u*8u + 4u, 512u*16u*8u, 4u, 0u };
    static const uint32_t xoff[8] = { 0u, 1u, 2u, 3u, 64u, 65u, 66u, 67u };

    for (uint32_t code = 0; code < 512u; code++) {
        uint32_t base = code * (16u * 8u);
        for (uint32_t y = 0; y < 8u; y++) {
            uint32_t yoff = y * 8u;
            for (uint32_t x = 0; x < 8u; x++) {
                uint8_t p = 0u;
                for (uint32_t pl = 0; pl < 4u; pl++) {
                    if (readbit(src, base + planeoff[pl] + yoff + xoff[x])) {
                        p |= (uint8_t)(1u << (3u - pl));
                    }
                }
                v->tiles[code][y][x] = p;
            }
        }
    }
}

static void decode_sprites(ShaolinsVideo *v, const uint8_t *src) {
    /* MAME shaolins.cpp:464-475 spritelayout (4-bpp 16x16, 256 sprites) */
    static const uint32_t planeoff[4] = { 256u*64u*8u + 4u, 256u*64u*8u, 4u, 0u };
    static const uint32_t xoff[16] = {
        0u, 1u, 2u, 3u, 64u, 65u, 66u, 67u,
        128u, 129u, 130u, 131u, 192u, 193u, 194u, 195u
    };

    for (uint32_t code = 0; code < 256u; code++) {
        uint32_t base = code * (64u * 8u);
        for (uint32_t y = 0; y < 16u; y++) {
            uint32_t yoff = ((y & 8u) ? 32u * 8u : 0u) + (y & 7u) * 8u;
            for (uint32_t x = 0; x < 16u; x++) {
                uint8_t p = 0u;
                for (uint32_t pl = 0; pl < 4u; pl++) {
                    if (readbit(src, base + planeoff[pl] + yoff + xoff[x])) {
                        p |= (uint8_t)(1u << (3u - pl));
                    }
                }
                v->sprites[code][y][x] = p;
            }
        }
    }
}

int shaolins_video_load_roms(ShaolinsVideo *v, const char *rom_dir) {
    static uint8_t tile_rom[0x4000];
    static uint8_t spr_rom[0x8000];
    uint8_t proms[0x0500];

    memset(v, 0, sizeof(*v));

    if (!load_exact(rom_dir, "shaolins.6",  &tile_rom[0x0000], 0x2000)) return 0;
    if (!load_exact(rom_dir, "shaolins.7",  &tile_rom[0x2000], 0x2000)) return 0;
    if (!load_exact(rom_dir, "kikrh14.bin", &spr_rom[0x0000],  0x4000)) return 0;
    if (!load_exact(rom_dir, "kikrh13.bin", &spr_rom[0x4000],  0x4000)) return 0;
    if (!load_exact(rom_dir, "kicker.a12",  &proms[0x0000],    0x0100)) return 0;
    if (!load_exact(rom_dir, "kicker.a13",  &proms[0x0100],    0x0100)) return 0;
    if (!load_exact(rom_dir, "kicker.a14",  &proms[0x0200],    0x0100)) return 0;
    if (!load_exact(rom_dir, "kicker.b8",   &proms[0x0300],    0x0100)) return 0;
    if (!load_exact(rom_dir, "kicker.f16",  &proms[0x0400],    0x0100)) return 0;

    build_palette(v, proms);
    decode_tiles(v, tile_rom);
    decode_sprites(v, spr_rom);
    return 1;
}

static inline void plot_native(ShaolinsVideo *v, int gx, int gy, uint32_t argb) {
    if (gx < 0 || gx > 255 || gy < 16 || gy > 239) {
        return;
    }
    int dx = 239 - gy;
    int dy = gx;
    v->fb[dy * SHAOLINS_FB_W + dx] = argb;
}

void shaolins_video_render(ShaolinsVideo *v, const uint8_t *mem, const ShaolinsHW *hw) {
    const uint8_t *spr1 = &mem[0x2800];
    const uint8_t *spr2 = &mem[0x3000];
    const uint8_t *cram = &mem[0x3800];
    const uint8_t *vram = &mem[0x3C00];
    int bank   = (int)(hw->state.palettebank & 0x07u);
    int flip   = hw->state.flip_screen ? 1 : 0;
    int scroll = ((int)hw->state.scroll + 1) & 0xFF;

    /* 1. 32x32 BG/HUD tilemap (cols 0..3 fixed HUD, cols 4..31 scrolled vertically) */
    for (int gy = 16; gy <= 239; gy++) {
        int src_gy = flip ? (255 - gy) : gy;
        for (int gx = 0; gx < 256; gx++) {
            int src_gx = flip ? (255 - gx) : gx;
            int col = src_gx >> 3;
            int my = (col >= 4) ? ((src_gy + scroll) & 0xFF) : src_gy;
            int row = my >> 3;
            int idx = row * 32 + col;
            uint8_t attr = cram[idx];
            uint32_t code = (uint32_t)vram[idx] + (((uint32_t)attr & 0x40u) << 2);
            int color = (int)(attr & 0x0Fu);
            int flipy = (attr & 0x20u) ? 1 : 0;
            int py = flipy ? (7 - (my & 7)) : (my & 7);
            int px = src_gx & 7;
            uint8_t pen = v->tiles[code & 0x1FFu][py][px];
            plot_native(v, gx, gy, v->char_palette[bank][color][pen]);
        }
    }

    /* 2. Max 24 sprites (16x16, CLUT transparency) */
    for (int offs = 23 * 2; offs >= 0; offs -= 2) {
        uint8_t s1a = spr1[offs];
        uint8_t s1b = spr1[offs + 1];
        uint8_t s2a = spr2[offs];
        uint8_t s2b = spr2[offs + 1];

        uint32_t code = s2b;
        int color = (int)(s1a & 0x0Fu);
        int flipx = !(s1a & 0x40u);
        int flipy = (s1a & 0x80u) ? 1 : 0;
        int sx = (int)s2a;
        int sy = 241 - (int)s1b - (flip ? 1 : 0);

        for (int py = 0; py < 16; py++) {
            int gy = sy + py;
            if (gy < 16 || gy > 239) continue;
            int src_y = flipy ? (15 - py) : py;
            for (int px = 0; px < 16; px++) {
                int gx = sx + px;
                if (gx < 0 || gx > 255) continue;
                int src_x = flipx ? (15 - px) : px;
                uint8_t pen = v->sprites[code][src_y][src_x];
                if (!v->spr_trans[color][pen]) {
                    plot_native(v, gx, gy, v->spr_palette[bank][color][pen]);
                }
            }
        }
    }
}

int shaolins_video_save_ppm(const ShaolinsVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", SHAOLINS_FB_W, SHAOLINS_FB_H);
    uint8_t row[SHAOLINS_FB_W * 3];
    for (int y = 0; y < SHAOLINS_FB_H; y++) {
        for (int x = 0; x < SHAOLINS_FB_W; x++) {
            uint32_t px = v->fb[y * SHAOLINS_FB_W + x];
            row[x * 3 + 0] = (uint8_t)((px >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((px >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(px & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

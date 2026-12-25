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

/* Exact Sanyo EZV20 resistor-network model from MAME mario.cpp:444-488 */
static int compute_mario_res_net(int inputs, int channel) {
    static const double R_rg[3] = { 1000.0, 470.0, 220.0 };
    static const double R_b[2]  = {  470.0, 220.0 };

    const double vcc     = 5.0;
    const double vBias   = 5.0;
    const double vOL     = 0.05;
    const double vOH     = 4.0;
    const double ttlHRes = 50.0;

    double rBias  = (channel == 2) ? 680.0 : 470.0;
    double minout = (channel == 2) ? 0.0   : 0.7;
    double cut    = (channel == 2) ? 0.7   : 0.0;
    int num       = (channel == 2) ? 2     : 3;
    const double *R = (channel == 2) ? R_b : R_rg;

    double rTotal = 0.0;
    double v = 0.0;
    for (int i = 0; i < num; i++) {
        if (!((inputs >> i) & 1) && R[i] != 0.0) {
            rTotal += 1.0 / R[i];
            v += vOL / R[i];
        }
    }
    rTotal += 1.0 / rBias;
    v += vBias / rBias;

    if (v / rTotal <= vOH) {
        for (int i = 0; i < num; i++) {
            if (((inputs >> i) & 1) && R[i] != 0.0) {
                rTotal += 1.0 / (R[i] + ttlHRes);
                v += vOH / (R[i] + ttlHRes);
            }
        }
    }

    v = v / rTotal - cut;
    if (v < minout) v = minout;

    /* RES_NET_MONITOR_SANYO_EZV20 */
    v = vcc - v - 0.7;
    if (v < 0.0) v = 0.0;
    if (v > vcc - 1.4) v = vcc - 1.4;
    v = (v / (vcc - 1.4)) * vcc;

    int val = (int)(v * 255.0 / vcc + 0.4);
    if (val < 0) val = 0;
    if (val > 255) val = 255;
    return val;
}

static void build_palette(MarioVideo *v, const uint8_t *prom) {
    uint8_t rgb[256][3];
    int max_val = 0;

    for (int i = 0; i < 256; i++) {
        uint8_t p = prom[i]; /* Lower 256B = Nintendo EZV20 monitor */
        int r = compute_mario_res_net((p >> 5) & 7, 0);
        int g = compute_mario_res_net((p >> 2) & 7, 1);
        int b = compute_mario_res_net(p & 3, 2);
        rgb[i][0] = (uint8_t)r;
        rgb[i][1] = (uint8_t)g;
        rgb[i][2] = (uint8_t)b;
        if (r > max_val) max_val = r;
        if (g > max_val) max_val = g;
        if (b > max_val) max_val = b;
    }

    for (int i = 0; i < 256; i++) {
        int r = rgb[i][0], g = rgb[i][1], b = rgb[i][2];
        if (max_val > 0 && max_val < 255) {
            r = (int)((double)r * 255.0 / (double)max_val + 0.5);
            g = (int)((double)g * 255.0 / (double)max_val + 0.5);
            b = (int)((double)b * 255.0 / (double)max_val + 0.5);
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
        }
        v->palette[i] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
}

static void decode_gfx(MarioVideo *v, const uint8_t *gfx1, const uint8_t *gfx2) {
    /* charlayout (mario.cpp:794-803): 512 8x8 2bpp, planes at 0x1000 (bit1) and 0x0000 (bit0) */
    for (int t = 0; t < 512; t++) {
        for (int y = 0; y < 8; y++) {
            uint8_t p0 = gfx1[0x1000 + t * 8 + y]; /* plane 0 -> MSB */
            uint8_t p1 = gfx1[0x0000 + t * 8 + y]; /* plane 1 -> LSB */
            for (int x = 0; x < 8; x++) {
                int sh = 7 - x;
                v->tiles[t][y][x] = (uint8_t)((((p0 >> sh) & 1u) << 1) | ((p1 >> sh) & 1u));
            }
        }
    }

    /* spritelayout (mario.cpp:806-817): 256 16x16 3bpp, planes at 0x4000 (MSB), 0x2000, 0x0000 (LSB) */
    for (int s = 0; s < 256; s++) {
        for (int y = 0; y < 16; y++) {
            uint8_t lp0 = gfx2[0x4000 + s * 16 + y];
            uint8_t lp1 = gfx2[0x2000 + s * 16 + y];
            uint8_t lp2 = gfx2[0x0000 + s * 16 + y];
            uint8_t rp0 = gfx2[0x5000 + s * 16 + y];
            uint8_t rp1 = gfx2[0x3000 + s * 16 + y];
            uint8_t rp2 = gfx2[0x1000 + s * 16 + y];
            for (int x = 0; x < 8; x++) {
                int sh = 7 - x;
                v->sprites[s][y][x]     = (uint8_t)((((lp0 >> sh) & 1u) << 2) | (((lp1 >> sh) & 1u) << 1) | ((lp2 >> sh) & 1u));
                v->sprites[s][y][x + 8] = (uint8_t)((((rp0 >> sh) & 1u) << 2) | (((rp1 >> sh) & 1u) << 1) | ((rp2 >> sh) & 1u));
            }
        }
    }
}

int mario_video_load_roms(MarioVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    uint8_t gfx1[0x2000];
    uint8_t gfx2[0x6000];
    uint8_t prom[0x0200];

    if (!load_exact(rom_dir, "tma1-v-3f.3f", &gfx1[0x0000], 0x1000) ||
        !load_exact(rom_dir, "tma1-v-3j.3j", &gfx1[0x1000], 0x1000) ||
        !load_exact(rom_dir, "tma1-v-7m.7m", &gfx2[0x0000], 0x1000) ||
        !load_exact(rom_dir, "tma1-v-7n.7n", &gfx2[0x1000], 0x1000) ||
        !load_exact(rom_dir, "tma1-v-7p.7p", &gfx2[0x2000], 0x1000) ||
        !load_exact(rom_dir, "tma1-v-7s.7s", &gfx2[0x3000], 0x1000) ||
        !load_exact(rom_dir, "tma1-v-7t.7t", &gfx2[0x4000], 0x1000) ||
        !load_exact(rom_dir, "tma1-v-7u.7u", &gfx2[0x5000], 0x1000) ||
        !load_exact(rom_dir, "tma1-c-4p.4p", prom,          0x0200)) {
        return 0;
    }

    decode_gfx(v, gfx1, gfx2);
    build_palette(v, prom);
    return 1;
}

void mario_video_render_frame(MarioVideo *v, const Z80CPU *cpu, const MarioHW *hw) {
    const uint8_t *vram = &cpu->mem[0x7400];
    const uint8_t *spr  = &cpu->mem[0x7000];
    int gbank = hw->state.gfx_bank ? 1 : 0;
    int pbank = hw->state.palette_bank ? 1 : 0;
    int flip  = hw->state.flip_screen ? 1 : 0;
    int scrolly = (int)hw->state.scroll + 17;

    /* Pass 1: 32x32 8x8 tilemap with vertical POW scroll (visarea y=16..239) */
    for (int dy = 0; dy < MARIO_FB_H; dy++) {
        int y = dy + 16;
        int ty = (flip ? (255 - y - scrolly) : (y + scrolly)) & 255;
        int row = (ty >> 3) & 31;
        int py = ty & 7;
        uint32_t *dst = &v->fb[dy * MARIO_FB_W];

        for (int dx = 0; dx < MARIO_FB_W; dx++) {
            int tx = flip ? (255 - dx) : dx;
            int col = (tx >> 3) & 31;
            int px = tx & 7;

            uint8_t tile_byte = vram[row * 32 + col];
            int code = (int)tile_byte + 256 * gbank;
            int color = 8 + (int)(tile_byte >> 5) + 16 * pbank;
            uint8_t pen = v->tiles[code][py][px];
            dst[dx] = v->palette[(color * 8 + pen) & 255];
        }
    }

    /* Pass 2: 16x16 3bpp sprites (mario.cpp:532-577) */
    uint8_t fmask = flip ? 0xFFu : 0x00u;
    for (int offs = 0; offs < 0x0400; offs += 4) {
        if (!spr[offs]) {
            continue;
        }
        int y = (spr[offs + 0] + (flip ? 0xF7 : 0xF9) + 1) & 0xFF;
        int x = spr[offs + 3];
        y = 240 - y;
        y ^= fmask;
        x ^= fmask;

        int code = (int)spr[offs + 2];
        int color = (int)(spr[offs + 1] & 0x0Fu) + 16 * pbank;
        int flipx = (spr[offs + 1] & 0x80u) != 0u;
        int flipy = (spr[offs + 1] & 0x40u) != 0u;

        if (flip) {
            y -= 14;
            x -= 7;
            flipx = !flipx;
            flipy = !flipy;
        } else {
            y += 1;
            x -= 8;
        }

        for (int py = 0; py < 16; py++) {
            int sy = y + py;
            if (sy < 16 || sy >= 240) {
                continue;
            }
            int src_y = flipy ? (15 - py) : py;
            uint32_t *row_fb = &v->fb[(sy - 16) * MARIO_FB_W];
            for (int px = 0; px < 16; px++) {
                int sx = x + px;
                if (sx < 0 || sx >= MARIO_FB_W) {
                    continue;
                }
                int src_x = flipx ? (15 - px) : px;
                uint8_t pen = v->sprites[code][src_y][src_x];
                if (pen != 0u) {
                    row_fb[sx] = v->palette[(color * 8 + pen) & 255];
                }
            }
        }
    }
}

int mario_video_save_ppm(const MarioVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }

    fprintf(fp, "P6\n%d %d\n255\n", MARIO_FB_W, MARIO_FB_H);
    uint8_t row_rgb[MARIO_FB_W * 3];
    for (int y = 0; y < MARIO_FB_H; y++) {
        const uint32_t *src = &v->fb[y * MARIO_FB_W];
        for (int x = 0; x < MARIO_FB_W; x++) {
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

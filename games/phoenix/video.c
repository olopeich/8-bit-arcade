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

/* Open-collector resistor network from MAME phoenix_v.cpp:50-58 & resnet.cpp:
 *   VCC=5V, VBIAS=5V, VOL=0.05V, rBias=100 ohm, rGnd=270 ohm, R={270, 1}
 */
static double compute_phoenix_res_net(int inputs) {
    static const double R[2] = { 270.0, 1.0 };
    const double vBias = 5.0;
    const double vOL   = 0.05;
    const double rBias = 100.0;
    const double rGnd  = 270.0;

    double rTotal = 1.0 / rBias + 1.0 / rGnd;
    double v      = vBias / rBias;
    for (int i = 0; i < 2; i++) {
        if (((inputs >> i) & 1) == 0) {
            rTotal += 1.0 / R[i];
            v      += vOL / R[i];
        }
    }
    return v / rTotal;
}

static void build_palette(PhoenixVideo *v, const uint8_t *proms) {
    double raw_lv[4];
    double min_v = 1e9, max_v = -1e9;
    for (int i = 0; i < 4; i++) {
        raw_lv[i] = compute_phoenix_res_net(i);
        if (raw_lv[i] < min_v) min_v = raw_lv[i];
        if (raw_lv[i] > max_v) max_v = raw_lv[i];
    }
    uint8_t lv[4];
    for (int i = 0; i < 4; i++) {
        double norm = (max_v > min_v) ? ((raw_lv[i] - min_v) / (max_v - min_v) * 255.0) : 0.0;
        int val = (int)(norm + 0.5);
        if (val < 0) val = 0;
        if (val > 255) val = 255;
        lv[i] = (uint8_t)val;
    }

    uint32_t rgb[256];
    for (int p = 0; p < 256; p++) {
        uint8_t lo = proms[p];
        uint8_t hi = proms[p + 256];
        int r_in = ((lo >> 0) & 1) | (((hi >> 0) & 1) << 1);
        int b_in = ((lo >> 1) & 1) | (((hi >> 1) & 1) << 1);
        int g_in = ((lo >> 2) & 1) | (((hi >> 2) & 1) << 1);
        rgb[p] = 0xFF000000u | ((uint32_t)lv[r_in] << 16) | ((uint32_t)lv[g_in] << 8) | (uint32_t)lv[b_in];
    }

    /* Native order: bitswap<7>(i, 6, 5, 1, 0, 4, 3, 2) */
    for (int i = 0; i < 256; i++) {
        int col = (i & 0x60) | ((i & 0x03) << 3) | ((i & 0x1C) >> 2);
        v->palette[i] = rgb[col];
    }
}

static void decode_tiles(uint8_t dst[256][8][8], const uint8_t *rom) {
    /* charlayout: plane 0 (MSB) at +0x800, plane 1 (LSB) at +0x000, xoffset={7..0} */
    for (int t = 0; t < 256; t++) {
        for (int y = 0; y < 8; y++) {
            uint8_t b0 = rom[0x800 + t * 8 + y];
            uint8_t b1 = rom[0x000 + t * 8 + y];
            for (int x = 0; x < 8; x++) {
                uint8_t p0 = (uint8_t)((b0 >> x) & 1u);
                uint8_t p1 = (uint8_t)((b1 >> x) & 1u);
                dst[t][y][x] = (uint8_t)((p0 << 1) | p1);
            }
        }
    }
}

int phoenix_video_load_roms(PhoenixVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    uint8_t bg_rom[0x1000];
    uint8_t fg_rom[0x1000];
    uint8_t proms[0x0200];

    if (!load_exact(rom_dir, "ic23.3d",      &bg_rom[0x000], 0x800) ||
        !load_exact(rom_dir, "ic24.4d",      &bg_rom[0x800], 0x800) ||
        !load_exact(rom_dir, "b1-ic39.3b",   &fg_rom[0x000], 0x800) ||
        !load_exact(rom_dir, "b2-ic40.4b",   &fg_rom[0x800], 0x800) ||
        !load_exact(rom_dir, "mmi6301.ic40", &proms[0x000],  0x100) ||
        !load_exact(rom_dir, "mmi6301.ic41", &proms[0x100],  0x100)) {
        return 0;
    }

    decode_tiles(v->bgtiles, bg_rom);
    decode_tiles(v->fgtiles, fg_rom);
    build_palette(v, proms);
    return 1;
}

void phoenix_video_render(PhoenixVideo *v, const uint8_t *mem, const PhoenixHW *hw) {
    const uint8_t *vram = &mem[0x4000];
    int pal_bank = hw->state.palette_bank & 1;
    int flip     = hw->state.cocktail_mode & 1;
    int scrollx  = hw->state.scrollx;

    for (int ny = 0; ny < PHOENIX_NATIVE_H; ny++) {
        int out_x = 207 - ny;
        int by = flip ? (255 - ny) : ny;
        int fy = flip ? (255 - ny) : ny;
        int bg_row_base = 0x800 + ((by >> 3) << 5);
        int fg_row_base = ((fy >> 3) << 5);
        int bpy = by & 7;
        int fpy = fy & 7;

        for (int nx = 0; nx < PHOENIX_NATIVE_W; nx++) {
            int bx = flip ? ((255 - nx - scrollx) & 255) : ((nx + scrollx) & 255);
            uint8_t bg_code = vram[bg_row_base + (bx >> 3)];
            uint8_t bg_pen  = v->bgtiles[bg_code][bpy][bx & 7];
            int bg_col = (bg_code >> 5) | (pal_bank << 4);
            uint32_t px_col = v->palette[(bg_col << 2) | bg_pen];

            int fx = flip ? (255 - nx) : nx;
            uint8_t fg_code = vram[fg_row_base + (fx >> 3)];
            uint8_t fg_pen  = v->fgtiles[fg_code][fpy][fx & 7];
            if (fg_pen != 0u) {
                int fg_col = (fg_code >> 5) | 0x08 | (pal_bank << 4);
                px_col = v->palette[(fg_col << 2) | fg_pen];
            }

            /* ROT90: out_x = 207 - ny, out_y = nx */
            v->fb[nx * PHOENIX_FB_W + out_x] = px_col;
        }
    }
}

int phoenix_video_save_ppm(const PhoenixVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }

    fprintf(fp, "P6\n%d %d\n255\n", PHOENIX_FB_W, PHOENIX_FB_H);
    uint8_t row_rgb[PHOENIX_FB_W * 3];
    for (int y = 0; y < PHOENIX_FB_H; y++) {
        const uint32_t *src = &v->fb[y * PHOENIX_FB_W];
        for (int x = 0; x < PHOENIX_FB_W; x++) {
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

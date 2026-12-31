#include "video.h"

#include <stdio.h>
#include <string.h>

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open ROM: %s\n", path);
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

static inline void plot_native(AmidarVideo *v, int gx, int gy, uint32_t argb) {
    if (gx < 0 || gx > 255 || gy < 16 || gy > 239) {
        return;
    }
    int dx = 239 - gy;
    int dy = gx;
    v->fb[dy * AMIDAR_FB_W + dx] = argb;
}

int amidar_video_load_roms(AmidarVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    if (!load_exact(rom_dir, "amidar.5f",  &v->gfx1[0x0000], 0x0800)) return 0;
    if (!load_exact(rom_dir, "amidar.5h",  &v->gfx1[0x0800], 0x0800)) return 0;
    if (!load_exact(rom_dir, "amidar.clr", v->prom, sizeof(v->prom))) return 0;

    /* Exact Konami (amidar1) resistor-weighted palette PROM (3R / 3G / 2B)
     * matching MAME galaxian_v.cpp output levels (max 224/224/217). */
    for (int i = 0; i < 32; i++) {
        uint8_t val = v->prom[i];
        uint32_t r = 0x1Du * (val & 1u) + 0x3Eu * ((val >> 1) & 1u) + 0x85u * ((val >> 2) & 1u);
        uint32_t g = 0x1Du * ((val >> 3) & 1u) + 0x3Eu * ((val >> 4) & 1u) + 0x85u * ((val >> 5) & 1u);
        uint32_t b = 0x45u * ((val >> 6) & 1u) + 0x94u * ((val >> 7) & 1u);
        v->palette[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    return 1;
}

void amidar_video_render_frame(AmidarVideo *v, const Z80CPU *cpu, const AmidarHW *hw) {
    /* turtles_draw_background (MAME galaxian_v.cpp:1058) */
    uint32_t bg = 0xFF000000u |
                  ((hw->bg_red   ? 0x55u : 0x00u) << 16) |
                  ((hw->bg_green ? 0x47u : 0x00u) << 8)  |
                  (hw->bg_blue   ? 0x55u : 0x00u);
    for (int i = 0; i < AMIDAR_FB_W * AMIDAR_FB_H; i++) {
        v->fb[i] = bg;
    }

    const uint8_t *plane0 = &v->gfx1[0x0000]; /* amidar.5f (MSB bit 1) */
    const uint8_t *plane1 = &v->gfx1[0x0800]; /* amidar.5h (LSB bit 0) */
    const uint8_t *vram   = &cpu->mem[0x9000];
    const uint8_t *attr   = &cpu->mem[0x9800];
    const int fx_on = hw->flip_x ? 1 : 0;
    const int fy_on = hw->flip_y ? 1 : 0;

    /* Layer 1: 32x32 column-scrolled tilemap (pen 0 transparent) */
    for (int row = 0; row < 32; row++) {
        for (int col = 0; col < 32; col++) {
            uint8_t code     = vram[row * 32 + col];
            uint8_t scroll_y = attr[col << 1];
            uint8_t color    = attr[(col << 1) | 1] & 0x07u;
            uint32_t cbase   = (uint32_t)color << 2;
            uint32_t tbase   = (uint32_t)code * 8u;

            for (int py = 0; py < 8; py++) {
                uint8_t b0 = plane0[tbase + (uint32_t)py];
                uint8_t b1 = plane1[tbase + (uint32_t)py];
                if ((b0 | b1) == 0u) continue;
                int gy = (row * 8 + py - (int)scroll_y) & 0xFF;
                if (fy_on) gy = 255 - gy;
                if (gy < 16 || gy > 239) continue;
                for (int px = 0; px < 8; px++) {
                    int bit = 7 - px;
                    uint8_t pen = (uint8_t)((((b0 >> bit) & 1u) << 1) | ((b1 >> bit) & 1u));
                    if (pen == 0u) continue;
                    int gx = col * 8 + px;
                    if (fx_on) gx = 255 - gx;
                    plot_native(v, gx, gy, v->palette[cbase + pen]);
                }
            }
        }
    }

    /* Layer 2: 8 x 16x16 sprites at 0x9840..0x985F (back-to-front, offs < 12 -> sy++) */
    const uint8_t *spr = &cpu->mem[0x9840];
    int clip_x0 = fx_on ? 0 : 1;
    int clip_x1 = fx_on ? 254 : 255;

    for (int offs = 0x1C; offs >= 0; offs -= 4) {
        int sx     = (int)spr[offs + 3] + 1;
        int sy     = (int)spr[offs];
        int sflipx = (spr[offs + 1] & 0x40u) ? 1 : 0;
        int sflipy = (spr[offs + 1] & 0x80u) ? 1 : 0;
        uint32_t code  = spr[offs + 1] & 0x3Fu;
        uint32_t color = spr[offs + 2] & 0x07u;
        uint32_t cbase = color << 2;

        if (fx_on) {
            sx = 240 - sx;
            sflipx = !sflipx;
        }
        if (fy_on) {
            sflipy = !sflipy;
        } else {
            sy = 240 - sy;
        }
        if (offs < 12) {
            sy++;
        }

        uint32_t sbase = code * 32u;
        for (int py = 0; py < 16; py++) {
            int gy = sy + py;
            if (gy < 16 || gy > 239) continue;
            int src_y = sflipy ? (15 - py) : py;
            int y_off = ((src_y & 8) ? 16 : 0) + (src_y & 7);

            for (int px = 0; px < 16; px++) {
                int gx = sx + px;
                if (gx < clip_x0 || gx > clip_x1) continue;
                int src_x = sflipx ? (15 - px) : px;
                uint32_t addr = sbase + (uint32_t)(((src_x & 8) ? 8 : 0) + y_off);
                int bit = 7 - (src_x & 7);
                uint8_t pen = (uint8_t)((((plane0[addr] >> bit) & 1u) << 1) |
                                        ((plane1[addr] >> bit) & 1u));
                if (pen == 0u) continue;
                plot_native(v, gx, gy, v->palette[cbase + pen]);
            }
        }
    }
}

int amidar_video_save_ppm(const AmidarVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return 0;
    fprintf(fp, "P6\n%d %d\n255\n", AMIDAR_FB_W, AMIDAR_FB_H);
    uint8_t row[AMIDAR_FB_W * 3];
    for (int y = 0; y < AMIDAR_FB_H; y++) {
        for (int x = 0; x < AMIDAR_FB_W; x++) {
            uint32_t p = v->fb[y * AMIDAR_FB_W + x];
            row[x * 3 + 0] = (uint8_t)((p >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((p >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(p & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

#include "video.h"
#include "hw.h"

#include <stdio.h>
#include <string.h>

/* Clean-room Galaxian/Scramble video renderer for Hunchback (BSD-3-Clause).
 * Native visible area: gx in [0..255], gy in [16..239] (256x224).
 * Rotated ROT90 to portrait framebuffer: 224x256 (dx = 239 - gy, dy = gx).
 */

static uint32_t g_palette[32];
static uint32_t g_fb[HUNCHBKS_FB_W * HUNCHBKS_FB_H];

static inline void plot_native(int gx, int gy, uint32_t argb) {
    if (gx < 0 || gx > 255 || gy < 16 || gy > 239) {
        return;
    }
    int dx = 239 - gy;
    int dy = gx;
    g_fb[dy * HUNCHBKS_FB_W + dx] = argb;
}

void hunchbks_video_init(const HunchbksHW *hw) {
    for (int i = 0; i < 32; i++) {
        uint8_t val = hw->prom[i];
        uint32_t r = 0x21u * (val & 1u) + 0x47u * ((val >> 1) & 1u) + 0x97u * ((val >> 2) & 1u);
        uint32_t g = 0x21u * ((val >> 3) & 1u) + 0x47u * ((val >> 4) & 1u) + 0x97u * ((val >> 5) & 1u);
        uint32_t b = 0x52u * ((val >> 6) & 1u) + 0xADu * ((val >> 7) & 1u);
        g_palette[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    memset(g_fb, 0, sizeof(g_fb));
}

void hunchbks_video_render(const HunchbksHW *hw) {
    const uint8_t *plane0 = &hw->gfx1[0x0000]; /* 5f_hb09.bin (MSB bit 1) */
    const uint8_t *plane1 = &hw->gfx1[0x0800]; /* 5h_hb10.bin (LSB bit 0) */
    const uint32_t bg = 0xFF000000u;

    for (int i = 0; i < HUNCHBKS_FB_W * HUNCHBKS_FB_H; i++) {
        g_fb[i] = bg;
    }

    int flip_x = hw->flip_x ? 1 : 0;
    int flip_y = hw->flip_y ? 1 : 0;

    /* 1. Background 32x32 tilemap with per-column scroll and color */
    for (int row = 0; row < 32; row++) {
        for (int col = 0; col < 32; col++) {
            uint8_t code     = hw->videoram[row * 32 + col];
            uint8_t scroll_y = hw->attributesram[(col << 1)];
            uint8_t color    = hw->attributesram[(col << 1) | 1] & 0x07u;
            uint32_t cbase   = (uint32_t)color << 2;
            uint32_t tbase   = (uint32_t)code * 8u;

            for (int py = 0; py < 8; py++) {
                uint8_t b0 = plane0[tbase + (uint32_t)py];
                uint8_t b1 = plane1[tbase + (uint32_t)py];
                if ((b0 | b1) == 0u) {
                    continue;
                }
                int gy = (row * 8 + py - (int)scroll_y) & 0xFF;
                if (flip_y) {
                    gy = 255 - gy;
                }
                if (gy < 16 || gy > 239) {
                    continue;
                }
                for (int px = 0; px < 8; px++) {
                    int bit = 7 - px;
                    uint8_t pen = (uint8_t)((((b0 >> bit) & 1u) << 1) | ((b1 >> bit) & 1u));
                    if (pen == 0u) {
                        continue;
                    }
                    int gx = col * 8 + px;
                    if (flip_x) {
                        gx = 255 - gx;
                    }
                    plot_native(gx, gy, g_palette[cbase + pen]);
                }
            }
        }
    }

    /* 2. Bullets (scrambold_draw_bullets: yellow single pixel) */
    const uint32_t bullet_col = 0xFFEFEF00u;
    for (int offs = 0; offs < 0x20; offs += 4) {
        int sy = 255 - (int)hw->bulletsram[offs + 1];
        int sx = 255 - (int)hw->bulletsram[offs + 3];
        if (flip_y) {
            sy = 255 - sy;
        }
        if (flip_x) {
            sx++;
        }
        sx -= 6;
        plot_native(sx, sy, bullet_col);
    }

    /* 3. Sprites (8 x 16x16, drawn back-to-front: offs = 28 down to 0) */
    int clip_x0 = flip_x ? 0 : 1;
    int clip_x1 = flip_x ? 254 : 255;

    for (int offs = 0x1C; offs >= 0; offs -= 4) {
        int sx     = (int)hw->spriteram[offs + 3] + 1;
        int sy     = (int)hw->spriteram[offs];
        int sflipx = (hw->spriteram[offs + 1] & 0x40u) ? 1 : 0;
        int sflipy = (hw->spriteram[offs + 1] & 0x80u) ? 1 : 0;
        uint32_t code  = hw->spriteram[offs + 1] & 0x3Fu;
        uint32_t color = hw->spriteram[offs + 2] & 0x07u;
        uint32_t cbase = color << 2;

        if (flip_x) {
            sx = 240 - sx;
            sflipx = !sflipx;
        }
        if (flip_y) {
            sflipy = !sflipy;
        } else {
            sy = 240 - sy;
        }
        /* Hardware quirk documented in MAME galaxold_v.cpp:1627 */
        if (offs < 12) {
            sy++;
        }

        uint32_t sbase = code * 32u;
        for (int py = 0; py < 16; py++) {
            int gy = sy + py;
            if (gy < 16 || gy > 239) {
                continue;
            }
            int src_y = sflipy ? (15 - py) : py;
            int y_off = ((src_y & 8) ? 16 : 0) + (src_y & 7);

            for (int px = 0; px < 16; px++) {
                int gx = sx + px;
                if (gx < clip_x0 || gx > clip_x1) {
                    continue;
                }
                int src_x = sflipx ? (15 - px) : px;
                uint32_t addr = sbase + (uint32_t)(((src_x & 8) ? 8 : 0) + y_off);
                int bit = 7 - (src_x & 7);
                uint8_t pen = (uint8_t)((((plane0[addr] >> bit) & 1u) << 1) |
                                        ((plane1[addr] >> bit) & 1u));
                if (pen == 0u) {
                    continue;
                }
                plot_native(gx, gy, g_palette[cbase + pen]);
            }
        }
    }
}

const uint32_t *hunchbks_video_framebuffer(void) {
    return g_fb;
}

int hunchbks_video_save_ppm(const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", HUNCHBKS_FB_W, HUNCHBKS_FB_H);
    uint8_t row[HUNCHBKS_FB_W * 3];
    for (int y = 0; y < HUNCHBKS_FB_H; y++) {
        for (int x = 0; x < HUNCHBKS_FB_W; x++) {
            uint32_t p = g_fb[y * HUNCHBKS_FB_W + x];
            row[x * 3 + 0] = (uint8_t)((p >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((p >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(p & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

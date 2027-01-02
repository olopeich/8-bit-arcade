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

static inline uint8_t nibble_swap(uint8_t x) {
    return (uint8_t)((x >> 4) | (x << 4));
}

static inline void plot_native(FroggerVideo *v, int gx, int gy, uint32_t argb) {
    if (gx < 0 || gx > 255 || gy < 16 || gy > 239) {
        return;
    }
    int dx = 239 - gy;
    int dy = gx;
    v->fb[dy * FROGGER_FB_W + dx] = argb;
}

int frogger_video_load_roms(FroggerVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    if (!load_exact(rom_dir, "frogger.607", &v->gfx1[0x0000], 0x0800)) return 0;
    if (!load_exact(rom_dir, "frogger.606", &v->gfx1[0x0800], 0x0800)) return 0;
    if (!load_exact(rom_dir, "pr-91.6l",    v->prom, sizeof(v->prom))) return 0;

    /* decode_frogger_gfx: swap D0 and D1 in second half (frogger.606) */
    for (int i = 0x0800; i < 0x1000; i++) {
        uint8_t b = v->gfx1[i];
        v->gfx1[i] = (uint8_t)((b & 0xFCu) | ((b & 0x01u) << 1) | ((b & 0x02u) >> 1));
    }

    /* Exact Konami resistor-weighted palette PROM (3R / 3G / 2B) */
    for (int i = 0; i < 32; i++) {
        uint8_t val = v->prom[i];
        uint32_t r = 0x1Du * (val & 1u) + 0x3Eu * ((val >> 1) & 1u) + 0x85u * ((val >> 2) & 1u);
        uint32_t g = 0x1Du * ((val >> 3) & 1u) + 0x3Eu * ((val >> 4) & 1u) + 0x85u * ((val >> 5) & 1u);
        uint32_t b = 0x45u * ((val >> 6) & 1u) + 0x94u * ((val >> 7) & 1u);
        v->palette[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    return 1;
}

void frogger_video_render_frame(FroggerVideo *v, const Z80CPU *cpu, const FroggerHW *hw) {
    const int fx_on = hw->flip_x ? 1 : 0;
    const int fy_on = hw->flip_y ? 1 : 0;

    /* frogger_draw_background (MAME galaxian_v.cpp):
     *   Horizontal split at gx = 128 between RGB(0, 0, 0x47) and black.
     */
    const uint32_t blue  = 0xFF000047u;
    const uint32_t black = 0xFF000000u;
    const uint32_t top_col = fx_on ? black : blue;
    const uint32_t bot_col = fx_on ? blue  : black;
    for (int dy = 0; dy < 128; dy++) {
        uint32_t *rowp = &v->fb[dy * FROGGER_FB_W];
        for (int dx = 0; dx < FROGGER_FB_W; dx++) rowp[dx] = top_col;
    }
    for (int dy = 128; dy < FROGGER_FB_H; dy++) {
        uint32_t *rowp = &v->fb[dy * FROGGER_FB_W];
        for (int dx = 0; dx < FROGGER_FB_W; dx++) rowp[dx] = bot_col;
    }

    const uint8_t *plane0 = &v->gfx1[0x0000]; /* frogger.607 */
    const uint8_t *plane1 = &v->gfx1[0x0800]; /* frogger.606 (D0<->D1 swapped) */
    const uint8_t *vram   = &cpu->mem[0xA800];
    const uint8_t *attr   = &cpu->mem[0xB000];

    /* Layer 1: 32x32 column-scrolled tilemap (pen 0 transparent) */
    for (int row = 0; row < 32; row++) {
        for (int col = 0; col < 32; col++) {
            uint8_t code      = vram[row * 32 + col];
            uint8_t scroll_y  = nibble_swap(attr[col << 1]); /* m_frogger_adjust */
            uint8_t raw_color = attr[(col << 1) | 1];
            uint8_t color     = (uint8_t)(((raw_color >> 1) & 0x03u) | ((raw_color << 2) & 0x04u));
            uint32_t cbase    = (uint32_t)color << 2;
            uint32_t tbase    = (uint32_t)code * 8u;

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

    /* Layer 2: 8 x 16x16 sprites at 0xB040..0xB05F (back-to-front) */
    const uint8_t *spr = &cpu->mem[0xB040];
    int clip_x0 = fx_on ? 0 : 1;
    int clip_x1 = fx_on ? 254 : 255;

    for (int sprnum = 7; sprnum >= 0; sprnum--) {
        int offs = sprnum * 4;
        int sx     = (int)spr[offs + 3] + 1;
        uint8_t base0 = nibble_swap(spr[offs]); /* m_frogger_adjust */
        int sflipx = (spr[offs + 1] & 0x40u) ? 1 : 0;
        int sflipy = (spr[offs + 1] & 0x80u) ? 1 : 0;
        uint32_t code      = spr[offs + 1] & 0x3Fu;
        uint8_t raw_color  = spr[offs + 2];
        uint32_t color     = (uint32_t)(((raw_color >> 1) & 0x03u) | ((raw_color << 2) & 0x04u));
        uint32_t cbase     = color << 2;

        uint8_t adj = (uint8_t)(base0 - (sprnum < 3 ? 1u : 0u));
        int sy;
        if (fx_on) {
            sx = 240 - sx;
            sflipx = !sflipx;
        }
        if (fy_on) {
            sy = (int)adj;
            sflipy = !sflipy;
        } else {
            sy = (int)(uint8_t)(240u - adj);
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

int frogger_video_save_ppm(const FroggerVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return 0;
    fprintf(fp, "P6\n%d %d\n255\n", FROGGER_FB_W, FROGGER_FB_H);
    uint8_t row[FROGGER_FB_W * 3];
    for (int y = 0; y < FROGGER_FB_H; y++) {
        for (int x = 0; x < FROGGER_FB_W; x++) {
            uint32_t p = v->fb[y * FROGGER_FB_W + x];
            row[x * 3 + 0] = (uint8_t)((p >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((p >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(p & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

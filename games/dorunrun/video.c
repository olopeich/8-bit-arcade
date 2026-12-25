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

static void build_palette(DorunrunVideo *v, const uint8_t *prom) {
    /* MAME docastle_state::palette (docastle.cpp:398-429):
     *   256-byte PROM: R=bits 7..5, G=bits 4..2, B=bits 1..0
     *   Duplicated across pen bit 3 (ignores top bit of 4bpp pixel)
     */
    for (int i = 0; i < 256; i++) {
        uint8_t p = prom[i];
        int r = 0x23 * ((p >> 5) & 1) + 0x4B * ((p >> 6) & 1) + 0x91 * ((p >> 7) & 1);
        int g = 0x23 * ((p >> 2) & 1) + 0x4B * ((p >> 3) & 1) + 0x91 * ((p >> 4) & 1);
        int b = 0x52 * ((p >> 0) & 1) + 0xAD * ((p >> 1) & 1);
        uint32_t col = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        int base = ((i & 0xF8) << 1) | (i & 0x07);
        v->palette[base | 0x00] = col;
        v->palette[base | 0x08] = col;
    }
}

static void decode_gfx(DorunrunVideo *v, const uint8_t *gfx1, const uint8_t *gfx2) {
    /* gfx_8x8x4_packed_msb: 512 chars, 32 bytes/char (4 bytes/row, high nibble first) */
    for (int t = 0; t < 512; t++) {
        const uint8_t *src = &gfx1[t * 32];
        for (int y = 0; y < 8; y++) {
            for (int xb = 0; xb < 4; xb++) {
                uint8_t byte = src[y * 4 + xb];
                v->tiles[t][y][xb * 2 + 0] = (uint8_t)(byte >> 4);
                v->tiles[t][y][xb * 2 + 1] = (uint8_t)(byte & 0x0Fu);
            }
        }
    }

    /* gfx_16x16x4_packed_msb: 256 sprites, 128 bytes/sprite (8 bytes/row, high nibble first) */
    for (int s = 0; s < 256; s++) {
        const uint8_t *src = &gfx2[s * 128];
        for (int y = 0; y < 16; y++) {
            for (int xb = 0; xb < 8; xb++) {
                uint8_t byte = src[y * 8 + xb];
                v->sprites[s][y][xb * 2 + 0] = (uint8_t)(byte >> 4);
                v->sprites[s][y][xb * 2 + 1] = (uint8_t)(byte & 0x0Fu);
            }
        }
    }
}

int dorunrun_video_load_roms(DorunrunVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    uint8_t gfx1[0x4000];
    uint8_t gfx2[0x8000];
    uint8_t prom[0x0100];

    if (!load_file_exact(rom_dir, "27128.a3",     gfx1,          0x4000) ||
        !load_file_exact(rom_dir, "2764.m4",      &gfx2[0x0000], 0x2000) ||
        !load_file_exact(rom_dir, "2764.l4",      &gfx2[0x2000], 0x2000) ||
        !load_file_exact(rom_dir, "2764.j4",      &gfx2[0x4000], 0x2000) ||
        !load_file_exact(rom_dir, "2764.h4",      &gfx2[0x6000], 0x2000) ||
        !load_file_exact(rom_dir, "dorunrun.clr", prom,          0x0100)) {
        return 0;
    }

    decode_gfx(v, gfx1, gfx2);
    build_palette(v, prom);
    return 1;
}

static void draw_tilemap_pass(DorunrunVideo *v, const Z80CPU *cpu, const DorunrunHW *hw, int fg_only) {
    const uint8_t *vram = &cpu->mem[0xB000];
    const uint8_t *cram = &cpu->mem[0xB400];

    /* MAME tilemap scrolldy(-32, -32) with visarea x=8..247, y=0..191 */
    for (int sy = 0; sy < DORUNRUN_FB_H; sy++) {
        int ty = hw->flip_screen ? ((223 - sy) & 255) : ((sy + 32) & 255);
        int row = (ty >> 3) & 31;
        int py = ty & 7;
        uint32_t *dst = &v->fb[sy * DORUNRUN_FB_W];

        for (int dx = 0; dx < DORUNRUN_FB_W; dx++) {
            int sx = dx + 8;
            int tx = hw->flip_screen ? (255 - sx) : sx;
            int col = (tx >> 3) & 31;
            int px = tx & 7;

            int idx = row * 32 + col;
            uint8_t attr = cram[idx];
            int code = ((int)vram[idx] + 8 * (int)(attr & 0x20u)) & 511;
            int color = (int)(attr & 0x1Fu);

            uint8_t pen = v->tiles[code][py][px];
            if (fg_only && (pen & 0x08u) != 0u) {
                continue; /* dorunrun transmask = 0xFF00 -> pens 0..7 are foreground */
            }
            dst[dx] = v->palette[(color * 16 + pen) & 511];
        }
    }
}

static void draw_sprites(DorunrunVideo *v, const Z80CPU *cpu, const DorunrunHW *hw) {
    const uint8_t *spr = &cpu->mem[0x3800];
    memset(v->prio, 1, sizeof(v->prio));

    /* MAME docastle_state::draw_sprites (docastle.cpp:472-554) */
    for (int offs = 0x1FC; offs >= 0; offs -= 4) {
        int sy = (int)spr[offs + 0] - 32;
        int sx = (((int)spr[offs + 1] + 8) & 0xFF) - 8;
        int color = (int)(spr[offs + 2] & 0x1Fu);
        int flipx = (spr[offs + 2] & 0x40u) ? 1 : 0;
        int flipy = (spr[offs + 2] & 0x80u) ? 1 : 0;
        int code = (int)spr[offs + 3];

        if (hw->flip_screen) {
            sx = 240 - sx;
            sy = 176 - sy;
            flipx = !flipx;
            flipy = !flipy;
        }

        for (int py = 0; py < 16; py++) {
            int dy = sy + py;
            if (dy < 0 || dy >= DORUNRUN_FB_H) {
                continue;
            }
            int src_y = flipy ? (15 - py) : py;
            uint32_t *row_fb = &v->fb[dy * DORUNRUN_FB_W];
            uint8_t *row_pr = v->prio[dy];

            for (int px = 0; px < 16; px++) {
                int x = sx + px;
                if (x < 8 || x >= 248) {
                    continue;
                }
                int src_x = flipx ? (15 - px) : px;
                uint8_t pen = v->sprites[code][src_y][src_x];

                /* Transmask 0x80FF: visible pens are 8..14; pen 15 is priority mask */
                if (pen >= 8u && pen <= 14u) {
                    if (row_pr[x] != 31u) {
                        row_fb[x - 8] = v->palette[(color * 16 + pen) & 511];
                    }
                    row_pr[x] = 31u;
                } else if (pen == 15u) {
                    row_pr[x] = 31u;
                }
            }
        }
    }
}

void dorunrun_video_render_frame(DorunrunVideo *v, const Z80CPU *cpu, const DorunrunHW *hw) {
    /* Pass 1: opaque tilemap background */
    draw_tilemap_pass(v, cpu, hw, 0);
    /* Pass 2: sprites with priority masking */
    draw_sprites(v, cpu, hw);
    /* Pass 3: foreground tilemap layer (pens 0..7 over sprites) */
    draw_tilemap_pass(v, cpu, hw, 1);
}

int dorunrun_video_save_ppm(const DorunrunVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }

    fprintf(fp, "P6\n%d %d\n255\n", DORUNRUN_FB_W, DORUNRUN_FB_H);
    uint8_t row_rgb[DORUNRUN_FB_W * 3];
    for (int y = 0; y < DORUNRUN_FB_H; y++) {
        const uint32_t *src = &v->fb[y * DORUNRUN_FB_W];
        for (int x = 0; x < DORUNRUN_FB_W; x++) {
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

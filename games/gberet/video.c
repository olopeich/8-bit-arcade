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

int gberet_video_load_roms(GberetVideo *v, const char *rom_dir) {
    static uint8_t tile_rom[0x4000];
    static uint8_t spr_rom[0x10000];
    uint8_t pal_prom[0x20];

    memset(v, 0, sizeof(*v));

    if (!load_file_exact(rom_dir, "577l07.3f", tile_rom, 0x4000)) return 0;
    if (!load_file_exact(rom_dir, "577l06.5e", &spr_rom[0x0000], 0x4000)) return 0;
    if (!load_file_exact(rom_dir, "577l05.4e", &spr_rom[0x4000], 0x4000)) return 0;
    if (!load_file_exact(rom_dir, "577l08.4f", &spr_rom[0x8000], 0x4000)) return 0;
    if (!load_file_exact(rom_dir, "577l04.3e", &spr_rom[0xC000], 0x4000)) return 0;
    if (!load_file_exact(rom_dir, "577h09.2f", pal_prom, 0x0020)) return 0;
    if (!load_file_exact(rom_dir, "577h11.6f", v->tile_lut, 0x0100)) return 0;
    if (!load_file_exact(rom_dir, "577h10.5f", v->spr_lut, 0x0100)) return 0;

    /* Resistor-weighted 3-3-2 palette PROM (MAME gberet.cpp:342-362) */
    for (int i = 0; i < 32; i++) {
        uint8_t p = pal_prom[i];
        uint32_t r = 0x21u * ((p >> 0) & 1u) + 0x47u * ((p >> 1) & 1u) + 0x97u * ((p >> 2) & 1u);
        uint32_t g = 0x21u * ((p >> 3) & 1u) + 0x47u * ((p >> 4) & 1u) + 0x97u * ((p >> 5) & 1u);
        uint32_t b = 0x52u * ((p >> 6) & 1u) + 0xADu * ((p >> 7) & 1u);
        v->palette[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }

    /* Decode 512 8x8 tiles (gfx_8x8x4_packed_msb: hi nibble = even x, lo nibble = odd x) */
    for (int code = 0; code < 512; code++) {
        int base = code * 32;
        for (int y = 0; y < 8; y++) {
            for (int x = 0; x < 8; x++) {
                uint8_t byte = tile_rom[base + y * 4 + (x >> 1)];
                v->tiles[code][y][x] = (uint8_t)((x & 1) ? (byte & 0x0Fu) : (byte >> 4));
            }
        }
    }

    /* Decode 512 16x16 sprites (gfx_8x8x4_row_2x2_group_packed_msb) */
    for (int code = 0; code < 512; code++) {
        int base = code * 128;
        for (int y = 0; y < 16; y++) {
            int yoff = ((y & 8) ? 64 : 0) + (y & 7) * 4;
            for (int x = 0; x < 16; x++) {
                int off = base + yoff + ((x & 8) ? 32 : 0) + ((x & 7) >> 1);
                uint8_t byte = spr_rom[off];
                v->sprites[code][y][x] = (uint8_t)((x & 1) ? (byte & 0x0Fu) : (byte >> 4));
            }
        }
    }

    return 1;
}

static void draw_tilemap_pass(GberetVideo *v, const Z80CPU *cpu, const GberetHW *hw,
                              int min_x, int max_x, int opaque_all) {
    const uint8_t *colorram = &cpu->mem[0xC000];
    const uint8_t *videoram = &cpu->mem[0xC800];
    int flip = hw->flip_screen ? 1 : 0;

    for (int sy = 16; sy < 240; sy++) {
        int fb_y = sy - 16;
        int ty_src = flip ? (255 - sy) : sy;
        int row = ty_src >> 3;
        int row_scroll = (int)hw->scroll[row] | (((int)hw->scroll[row | 0x20] & 1) << 8);
        uint32_t *dst_row = &v->fb[fb_y * GBERET_FB_W];

        for (int sx = min_x; sx < max_x; sx++) {
            int tx_src = flip ? (255 - sx) : sx;
            int mx = (tx_src + row_scroll) & 511;
            int col = mx >> 3;
            int tidx = (row << 6) | col;
            uint8_t attr = colorram[tidx];

            if (!opaque_all && (attr & 0x80u) != 0u) {
                continue; /* Pass 3 only draws category 0 (high priority over sprites) */
            }

            int code = (int)videoram[tidx] | (((int)attr & 0x40) << 2);
            int color = (int)(attr & 0x0Fu);
            int px = mx & 7;
            int py = ty_src & 7;
            /* TILE_FLIPYX((attr & 0x30) >> 4): bit 0 = FLIPX, bit 1 = FLIPY */
            if (attr & 0x10u) px = 7 - px;
            if (attr & 0x20u) py = 7 - py;

            uint8_t pix = v->tiles[code][py][px];
            uint8_t lut = (uint8_t)(v->tile_lut[(color << 4) | pix] & 0x0Fu);
            if (!opaque_all && lut == 0u) {
                continue; /* transparent pen 0x10 */
            }
            dst_row[sx] = v->palette[lut | 0x10u];
        }
    }
}

static void draw_sprites(GberetVideo *v, const Z80CPU *cpu, const GberetHW *hw,
                         int min_x, int max_x) {
    /* MAME gberet.cpp:416-419: ctrl[3] bit 3 selects spriteram2 (0xD000) vs spriteram (0xD100) */
    const uint8_t *sr = (hw->ctrl[3] & 0x08u) ? &cpu->mem[0xD000] : &cpu->mem[0xD100];
    int flip = hw->flip_screen ? 1 : 0;

    for (int offs = 0; offs < 0xC0; offs += 4) {
        if (sr[offs + 3] == 0u) {
            continue;
        }
        uint8_t attr = sr[offs + 1];
        int code = (int)sr[offs + 0] | (((int)attr & 0x40) << 2);
        int color = (int)(attr & 0x0Fu);
        int sx0 = (int)sr[offs + 2] - 2 * (int)(attr & 0x80u);
        int sy0 = (int)sr[offs + 3];
        int fx = (attr & 0x10u) != 0u;
        int fy = (attr & 0x20u) != 0u;

        if (flip) {
            sx0 = 240 - sx0;
            sy0 = 240 - sy0;
            fx = !fx;
            fy = !fy;
        }

        const uint8_t *lut_row = &v->spr_lut[color << 4];

        for (int dy = 0; dy < 16; dy++) {
            int sy = sy0 + dy;
            if (sy < 16 || sy >= 240) {
                continue;
            }
            int py = fy ? (15 - dy) : dy;
            uint32_t *dst_row = &v->fb[(sy - 16) * GBERET_FB_W];

            for (int dx = 0; dx < 16; dx++) {
                int sx = sx0 + dx;
                if (sx < min_x || sx >= max_x) {
                    continue;
                }
                int px = fx ? (15 - dx) : dx;
                uint8_t pix = v->sprites[code][py][px];
                uint8_t lut = (uint8_t)(lut_row[pix] & 0x0Fu);
                if (lut != 0u) {
                    dst_row[sx] = v->palette[lut];
                }
            }
        }
    }
}

void gberet_video_render_frame(GberetVideo *v, const Z80CPU *cpu, const GberetHW *hw) {
    int min_x = 0;
    int max_x = GBERET_FB_W;

    if (hw->ctrl[3] & 0x80u) {
        uint32_t bg = v->palette[0];
        for (int i = 0; i < GBERET_FB_W * GBERET_FB_H; i++) {
            v->fb[i] = bg;
        }
        min_x = 8;
        max_x = GBERET_FB_W - 8;
    }

    draw_tilemap_pass(v, cpu, hw, min_x, max_x, 1);
    draw_sprites(v, cpu, hw, min_x, max_x);
    draw_tilemap_pass(v, cpu, hw, min_x, max_x, 0);
}

int gberet_video_save_ppm(const GberetVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open PPM for write: %s\n", path);
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", GBERET_FB_W, GBERET_FB_H);
    uint8_t row[GBERET_FB_W * 3];
    for (int y = 0; y < GBERET_FB_H; y++) {
        const uint32_t *src = &v->fb[y * GBERET_FB_W];
        for (int x = 0; x < GBERET_FB_W; x++) {
            uint32_t p = src[x];
            row[x * 3 + 0] = (uint8_t)((p >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((p >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(p & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

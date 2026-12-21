#include "video.h"

#include <stdio.h>
#include <string.h>

static inline uint8_t readbit(const uint8_t *src, uint32_t bitnum) {
    return (uint8_t)((src[bitnum >> 3] >> (7u - (bitnum & 7u))) & 1u);
}

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open GFX ROM: %s\n", path);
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

static void decode_chars(CommandoVideo *v, const uint8_t *src) {
    /* MAME commando.cpp:477-486 charlayout (2bpp 8x8) */
    static const uint32_t planeoff[2] = { 4u, 0u };
    static const uint32_t xoff[8] = { 0u, 1u, 2u, 3u, 8u, 9u, 10u, 11u };

    for (uint32_t code = 0; code < 1024u; code++) {
        uint32_t base = code * (16u * 8u);
        for (uint32_t y = 0; y < 8u; y++) {
            uint32_t yoff = y * 16u;
            for (uint32_t x = 0; x < 8u; x++) {
                uint8_t p = 0u;
                for (uint32_t pl = 0; pl < 2u; pl++) {
                    if (readbit(src, base + planeoff[pl] + yoff + xoff[x])) {
                        p |= (uint8_t)(1u << (1u - pl));
                    }
                }
                v->chars[code][y][x] = p;
            }
        }
    }
}

static void decode_tiles(CommandoVideo *v, const uint8_t *src) {
    /* MAME commando.cpp:488-499 tilelayout (3bpp 16x16) */
    static const uint32_t planeoff[3] = { 0u, 0x08000u * 8u, 0x10000u * 8u };
    static const uint32_t xoff[16] = {
        0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u,
        128u, 129u, 130u, 131u, 132u, 133u, 134u, 135u
    };

    for (uint32_t code = 0; code < 1024u; code++) {
        uint32_t base = code * (32u * 8u);
        for (uint32_t y = 0; y < 16u; y++) {
            uint32_t yoff = y * 8u;
            for (uint32_t x = 0; x < 16u; x++) {
                uint8_t p = 0u;
                for (uint32_t pl = 0; pl < 3u; pl++) {
                    if (readbit(src, base + planeoff[pl] + yoff + xoff[x])) {
                        p |= (uint8_t)(1u << (2u - pl));
                    }
                }
                v->tiles[code][y][x] = p;
            }
        }
    }
}

static void decode_sprites(CommandoVideo *v, const uint8_t *src) {
    /* MAME commando.cpp:501-512 spritelayout (4bpp 16x16, 768 sprites) */
    static const uint32_t planeoff[4] = {
        0x0C000u * 8u + 4u, 0x0C000u * 8u, 4u, 0u
    };
    static const uint32_t xoff[16] = {
        0u, 1u, 2u, 3u, 8u, 9u, 10u, 11u,
        256u, 257u, 258u, 259u, 264u, 265u, 266u, 267u
    };

    for (uint32_t code = 0; code < 768u; code++) {
        uint32_t base = code * (64u * 8u);
        for (uint32_t y = 0; y < 16u; y++) {
            uint32_t yoff = y * 16u;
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

int commando_video_load_roms(CommandoVideo *v, const char *rom_dir) {
    static uint8_t chars_rom[0x4000];
    static uint8_t tiles_rom[0x18000];
    static uint8_t spr_rom[0x18000];
    uint8_t prom_r[0x100], prom_g[0x100], prom_b[0x100];

    memset(v, 0, sizeof(*v));

    if (!load_exact(rom_dir, "vt01.5d", chars_rom, 0x4000)) return 0;

    if (!load_exact(rom_dir, "vt11.5a",  &tiles_rom[0x00000], 0x4000)) return 0;
    if (!load_exact(rom_dir, "vt12.6a",  &tiles_rom[0x04000], 0x4000)) return 0;
    if (!load_exact(rom_dir, "vt13.7a",  &tiles_rom[0x08000], 0x4000)) return 0;
    if (!load_exact(rom_dir, "vt14.8a",  &tiles_rom[0x0C000], 0x4000)) return 0;
    if (!load_exact(rom_dir, "vt15.9a",  &tiles_rom[0x10000], 0x4000)) return 0;
    if (!load_exact(rom_dir, "vt16.10a", &tiles_rom[0x14000], 0x4000)) return 0;

    if (!load_exact(rom_dir, "vt05.7e",  &spr_rom[0x00000], 0x4000)) return 0;
    if (!load_exact(rom_dir, "vt06.8e",  &spr_rom[0x04000], 0x4000)) return 0;
    if (!load_exact(rom_dir, "vt07.9e",  &spr_rom[0x08000], 0x4000)) return 0;
    if (!load_exact(rom_dir, "vt08.7h",  &spr_rom[0x0C000], 0x4000)) return 0;
    if (!load_exact(rom_dir, "vt09.8h",  &spr_rom[0x10000], 0x4000)) return 0;
    if (!load_exact(rom_dir, "vt10.9h",  &spr_rom[0x14000], 0x4000)) return 0;

    if (!load_exact(rom_dir, "vtb1.1d", prom_r, 0x100)) return 0;
    if (!load_exact(rom_dir, "vtb2.2d", prom_g, 0x100)) return 0;
    if (!load_exact(rom_dir, "vtb3.3d", prom_b, 0x100)) return 0;

    /* RGB_444_PROMS */
    for (int i = 0; i < 256; i++) {
        uint32_t r = prom_r[i] & 0x0Fu; r = (r << 4) | r;
        uint32_t g = prom_g[i] & 0x0Fu; g = (g << 4) | g;
        uint32_t b = prom_b[i] & 0x0Fu; b = (b << 4) | b;
        v->palette[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }

    decode_chars(v, chars_rom);
    decode_tiles(v, tiles_rom);
    decode_sprites(v, spr_rom);
    return 1;
}

void commando_video_render_frame(CommandoVideo *v, const Z80CPU *cpu, const CommandoHW *hw) {
    const uint8_t *fg_vram = &cpu->mem[0xD000];
    const uint8_t *fg_cram = &cpu->mem[0xD400];
    const uint8_t *bg_vram = &cpu->mem[0xD800];
    const uint8_t *bg_cram = &cpu->mem[0xDC00];
    int flip = hw->flip_screen ? 1 : 0;

    int scrollx = (int)hw->scroll_x[0] | ((int)hw->scroll_x[1] << 8);
    int scrolly = (int)hw->scroll_y[0] | ((int)hw->scroll_y[1] << 8);

    /* 1. Background tilemap (32x32 16x16 tiles, TILEMAP_SCAN_COLS, colors 0..127) */
    for (int ny = 0; ny < COMMANDO_NATIVE_H; ny++) {
        int sy = 16 + ny;
        int ty_src = flip ? (255 - sy) : sy;
        int my = (ty_src + scrolly) & 511;
        int row = my >> 4;
        uint32_t *dst_row = &v->native_fb[ny * COMMANDO_NATIVE_W];

        for (int sx = 0; sx < COMMANDO_NATIVE_W; sx++) {
            int tx_src = flip ? (255 - sx) : sx;
            int mx = (tx_src + scrollx) & 511;
            int col = mx >> 4;
            int tidx = (col << 5) | row;
            uint8_t attr = bg_cram[tidx];
            int code = (int)bg_vram[tidx] | (((int)attr & 0xC0) << 2);
            int color = (int)(attr & 0x0Fu);
            int px = mx & 15;
            int py = my & 15;
            if (attr & 0x10u) px = 15 - px;
            if (attr & 0x20u) py = 15 - py;
            dst_row[sx] = v->palette[(color << 3) | v->tiles[code][py][px]];
        }
    }

    /* 2. Sprites from buffered DMA (96 sprites, colors 128..191, transpen 15) */
    const uint8_t *sr = hw->spr_buf;
    for (int offs = 0x180 - 4; offs >= 0; offs -= 4) {
        uint8_t attr = sr[offs + 1];
        int bank = (attr >> 6) & 3;
        if (bank >= 3) {
            continue;
        }
        int code = (int)sr[offs] + 256 * bank;
        int color = (attr >> 4) & 3;
        int fx = (attr & 0x04u) != 0u;
        int fy = (attr & 0x08u) != 0u;
        int sx0 = (int)sr[offs + 3] - (((int)attr & 1) << 8);
        int sy0 = (int)sr[offs + 2];

        if (flip) {
            sx0 = 240 - sx0;
            sy0 = 240 - sy0;
            fx = !fx;
            fy = !fy;
        }

        int pal_base = 128 + (color << 4);
        for (int dy = 0; dy < 16; dy++) {
            int sy = sy0 + dy;
            if (sy < 16 || sy >= 240) {
                continue;
            }
            int py = fy ? (15 - dy) : dy;
            uint32_t *dst_row = &v->native_fb[(sy - 16) * COMMANDO_NATIVE_W];

            for (int dx = 0; dx < 16; dx++) {
                int sx = sx0 + dx;
                if (sx < 0 || sx >= COMMANDO_NATIVE_W) {
                    continue;
                }
                int px = fx ? (15 - dx) : dx;
                uint8_t pix = v->sprites[code][py][px];
                if (pix != 15u) {
                    dst_row[sx] = v->palette[pal_base + pix];
                }
            }
        }
    }

    /* 3. Foreground text layer (32x32 8x8 chars, TILEMAP_SCAN_ROWS, colors 192..255, transpen 3) */
    for (int ny = 0; ny < COMMANDO_NATIVE_H; ny++) {
        int sy = 16 + ny;
        int ty_src = flip ? (255 - sy) : sy;
        int row = ty_src >> 3;
        uint32_t *dst_row = &v->native_fb[ny * COMMANDO_NATIVE_W];

        for (int sx = 0; sx < COMMANDO_NATIVE_W; sx++) {
            int tx_src = flip ? (255 - sx) : sx;
            int col = tx_src >> 3;
            int tidx = (row << 5) | col;
            uint8_t attr = fg_cram[tidx];
            int code = (int)fg_vram[tidx] | (((int)attr & 0xC0) << 2);
            int color = (int)(attr & 0x0Fu);
            int px = tx_src & 7;
            int py = ty_src & 7;
            if (attr & 0x10u) px = 7 - px;
            if (attr & 0x20u) py = 7 - py;
            uint8_t pix = v->chars[code][py][px];
            if (pix != 3u) {
                dst_row[sx] = v->palette[192 + (color << 2) + pix];
            }
        }
    }

    /* 4. Rotate native 256x224 -> vertical ROT270 224x256 */
    for (int ny = 0; ny < COMMANDO_NATIVE_H; ny++) {
        const uint32_t *src_row = &v->native_fb[ny * COMMANDO_NATIVE_W];
        int out_x = ny;
        for (int nx = 0; nx < COMMANDO_NATIVE_W; nx++) {
            int out_y = 255 - nx;
            v->fb[out_y * COMMANDO_FB_W + out_x] = src_row[nx];
        }
    }
}

int commando_video_save_ppm(const CommandoVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open PPM for write: %s\n", path);
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", COMMANDO_FB_W, COMMANDO_FB_H);
    uint8_t row[COMMANDO_FB_W * 3];
    for (int y = 0; y < COMMANDO_FB_H; y++) {
        const uint32_t *src = &v->fb[y * COMMANDO_FB_W];
        for (int x = 0; x < COMMANDO_FB_W; x++) {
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

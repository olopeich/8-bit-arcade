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

static void decode_chars(BlktigerVideo *v, const uint8_t *src) {
    /* MAME blktiger.cpp:692-701 charlayout (2-bpp 8x8, 2048 chars) */
    static const uint32_t planeoff[2] = { 4u, 0u };
    static const uint32_t xoff[8] = { 0u, 1u, 2u, 3u, 8u, 9u, 10u, 11u };

    for (uint32_t code = 0; code < 2048u; code++) {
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

static void decode_16x16_4bpp(uint8_t dst[2048][16][16], const uint8_t *src) {
    /* MAME blktiger.cpp:703-714 spritelayout (4-bpp 16x16, 2048 entries) */
    static const uint32_t planeoff[4] = {
        0x20000u * 8u + 4u, 0x20000u * 8u, 4u, 0u
    };
    static const uint32_t xoff[16] = {
        0u, 1u, 2u, 3u, 8u, 9u, 10u, 11u,
        256u, 257u, 258u, 259u, 264u, 265u, 266u, 267u
    };

    for (uint32_t code = 0; code < 2048u; code++) {
        uint32_t base = code * (32u * 16u);
        for (uint32_t y = 0; y < 16u; y++) {
            uint32_t yoff = y * 16u;
            for (uint32_t x = 0; x < 16u; x++) {
                uint8_t p = 0u;
                for (uint32_t pl = 0; pl < 4u; pl++) {
                    if (readbit(src, base + planeoff[pl] + yoff + xoff[x])) {
                        p |= (uint8_t)(1u << (3u - pl));
                    }
                }
                dst[code][y][x] = p;
            }
        }
    }
}

int blktiger_video_load_roms(BlktigerVideo *v, const char *rom_dir) {
    static uint8_t chars_rom[0x08000];
    static uint8_t tiles_rom[0x40000];
    static uint8_t spr_rom[0x40000];

    memset(v, 0, sizeof(*v));

    if (!load_exact(rom_dir, "bd-15.2n", chars_rom, 0x08000)) return 0;

    if (!load_exact(rom_dir, "bd-12.5b", &tiles_rom[0x00000], 0x10000)) return 0;
    if (!load_exact(rom_dir, "bd-11.4b", &tiles_rom[0x10000], 0x10000)) return 0;
    if (!load_exact(rom_dir, "bd-14.9b", &tiles_rom[0x20000], 0x10000)) return 0;
    if (!load_exact(rom_dir, "bd-13.8b", &tiles_rom[0x30000], 0x10000)) return 0;

    if (!load_exact(rom_dir, "bd-08.5a", &spr_rom[0x00000], 0x10000)) return 0;
    if (!load_exact(rom_dir, "bd-07.4a", &spr_rom[0x10000], 0x10000)) return 0;
    if (!load_exact(rom_dir, "bd-10.9a", &spr_rom[0x20000], 0x10000)) return 0;
    if (!load_exact(rom_dir, "bd-09.8a", &spr_rom[0x30000], 0x10000)) return 0;

    decode_chars(v, chars_rom);
    decode_16x16_4bpp(v->tiles, tiles_rom);
    decode_16x16_4bpp(v->sprites, spr_rom);
    return 1;
}

static void update_palette(BlktigerVideo *v, const Z80CPU *cpu) {
    /* MAME blktiger.cpp:555-556, 783: xBRG_444 split across 0xD800 (low) and 0xDC00 (ext) */
    const uint8_t *pal_lo = &cpu->mem[0xD800];
    const uint8_t *pal_hi = &cpu->mem[0xDC00];
    for (int i = 0; i < 1024; i++) {
        uint8_t lo = pal_lo[i];
        uint8_t hi = pal_hi[i];
        uint32_t r = (uint32_t)((lo >> 4) & 0x0Fu); r = (r << 4) | r;
        uint32_t g = (uint32_t)(lo & 0x0Fu);        g = (g << 4) | g;
        uint32_t b = (uint32_t)(hi & 0x0Fu);        b = (b << 4) | b;
        v->palette[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
}

static inline uint32_t bg_tile_offset(int col, int row, int layout_8x4) {
    if (layout_8x4) {
        /* 128x64 tiles (blktiger.cpp:282-286) */
        return (uint32_t)((col & 0x0F) + ((row & 0x0F) << 4) + ((col & 0x70) << 4) + ((row & 0x30) << 7));
    }
    /* 64x128 tiles (blktiger.cpp:288-292) */
    return (uint32_t)((col & 0x0F) + ((row & 0x0F) << 4) + ((col & 0x30) << 4) + ((row & 0x70) << 6));
}

static void draw_bg_layer(BlktigerVideo *v, const BlktigerHW *hw, int front_half) {
    static const uint8_t  k_split[16]  = { 3,3,2,2, 1,1,0,0, 0,0,0,0, 0,0,0,0 };
    static const uint16_t k_bgmask[4]  = { 0x8000u, 0x800Fu, 0x80FFu, 0x8FFFu };
    static const uint16_t k_fgmask[4]  = { 0xFFFFu, 0xFFF0u, 0xFF00u, 0xF000u };
    const uint16_t *tmask = front_half ? k_fgmask : k_bgmask;

    int layout_8x4 = hw->screen_layout ? 1 : 0;
    int map_w_mask = layout_8x4 ? 2047 : 1023;
    int map_h_mask = layout_8x4 ? 1023 : 2047;
    int scrollx = (int)hw->scroll_x[0] | ((int)hw->scroll_x[1] << 8);
    int scrolly = (int)hw->scroll_y[0] | ((int)hw->scroll_y[1] << 8);
    int flip = hw->flip_screen ? 1 : 0;

    for (int fy = 0; fy < BLKTIGER_FB_H; fy++) {
        int sy = 16 + fy;
        int ty_src = flip ? (255 - sy) : sy;
        int my = (ty_src + scrolly) & map_h_mask;
        int row = my >> 4;
        int py  = my & 15;
        uint32_t *dst_row = &v->fb[fy * BLKTIGER_FB_W];

        for (int fx = 0; fx < BLKTIGER_FB_W; fx++) {
            int tx_src = flip ? (255 - fx) : fx;
            int mx = (tx_src + scrollx) & map_w_mask;
            int col = mx >> 4;
            int px  = mx & 15;

            uint32_t idx = bg_tile_offset(col, row, layout_8x4);
            uint8_t lo   = hw->scrollram[idx * 2u];
            uint8_t attr = hw->scrollram[idx * 2u + 1u];
            uint32_t code  = ((uint32_t)lo | ((uint32_t)(attr & 0x07u) << 8)) & 2047u;
            uint32_t color = (uint32_t)((attr & 0x78u) >> 3);
            if (attr & 0x80u) {
                px = 15 - px;
            }

            uint8_t pen = v->tiles[code][py][px];
            uint16_t mask = tmask[k_split[color]];
            if (((mask >> pen) & 1u) == 0u) {
                dst_row[fx] = v->palette[0x000u + color * 16u + pen];
            }
        }
    }
}

static void draw_sprites(BlktigerVideo *v, const BlktigerHW *hw) {
    const uint8_t *spr = hw->spr_buf;
    int flip = hw->flip_screen ? 1 : 0;

    for (int offs = 0x200 - 4; offs >= 0; offs -= 4) {
        int attr  = spr[offs + 1];
        int sx    = spr[offs + 3] - ((attr & 0x10) << 4);
        int sy    = spr[offs + 2];
        uint32_t code  = ((uint32_t)spr[offs] | ((uint32_t)(attr & 0xE0) << 3)) & 2047u;
        uint32_t color = (uint32_t)(attr & 0x07);
        int flipx = (attr & 0x08) ? 1 : 0;
        int flipy = flip;

        if (flip) {
            sx = 240 - sx;
            sy = 240 - sy;
            flipx = !flipx;
        }

        uint32_t pal_base = 0x200u + color * 16u;
        for (int py = 0; py < 16; py++) {
            int dy = sy + py;
            if (dy < 16 || dy >= 240) {
                continue;
            }
            int fy = dy - 16;
            int src_y = flipy ? (15 - py) : py;
            uint32_t *dst_row = &v->fb[fy * BLKTIGER_FB_W];

            for (int px = 0; px < 16; px++) {
                int dx = sx + px;
                if (dx < 0 || dx >= BLKTIGER_FB_W) {
                    continue;
                }
                int src_x = flipx ? (15 - px) : px;
                uint8_t pen = v->sprites[code][src_y][src_x];
                if (pen != 15u) {
                    dst_row[dx] = v->palette[pal_base + pen];
                }
            }
        }
    }
}

static void draw_tx_layer(BlktigerVideo *v, const Z80CPU *cpu, const BlktigerHW *hw) {
    const uint8_t *tx_vram = &cpu->mem[0xD000];
    int flip = hw->flip_screen ? 1 : 0;

    for (int fy = 0; fy < BLKTIGER_FB_H; fy++) {
        int sy = 16 + fy;
        int ty_src = flip ? (255 - sy) : sy;
        int row = ty_src >> 3;
        int py  = ty_src & 7;
        uint32_t *dst_row = &v->fb[fy * BLKTIGER_FB_W];

        for (int fx = 0; fx < BLKTIGER_FB_W; fx++) {
            int tx_src = flip ? (255 - fx) : fx;
            int col = tx_src >> 3;
            int px  = tx_src & 7;

            uint32_t idx = (uint32_t)(row * 32 + col);
            uint8_t lo   = tx_vram[idx];
            uint8_t attr = tx_vram[idx + 0x400u];
            uint32_t code  = ((uint32_t)lo | ((uint32_t)(attr & 0xE0u) << 3)) & 2047u;
            uint32_t color = (uint32_t)(attr & 0x1Fu);

            uint8_t pen = v->chars[code][py][px];
            if (pen != 3u) {
                dst_row[fx] = v->palette[0x300u + color * 4u + pen];
            }
        }
    }
}

void blktiger_video_render_frame(BlktigerVideo *v, const Z80CPU *cpu, const BlktigerHW *hw) {
    update_palette(v, cpu);

    uint32_t bg_fill = v->palette[1023];
    for (int i = 0; i < BLKTIGER_FB_W * BLKTIGER_FB_H; i++) {
        v->fb[i] = bg_fill;
    }

    if (hw->bgon) {
        draw_bg_layer(v, hw, 0);
    }
    if (hw->objon) {
        draw_sprites(v, hw);
    }
    if (hw->bgon) {
        draw_bg_layer(v, hw, 1);
    }
    if (hw->chon) {
        draw_tx_layer(v, cpu, hw);
    }
}

int blktiger_video_save_ppm(const BlktigerVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", BLKTIGER_FB_W, BLKTIGER_FB_H);
    uint8_t row_buf[BLKTIGER_FB_W * 3];
    for (int y = 0; y < BLKTIGER_FB_H; y++) {
        const uint32_t *src = &v->fb[y * BLKTIGER_FB_W];
        for (int x = 0; x < BLKTIGER_FB_W; x++) {
            uint32_t p = src[x];
            row_buf[x * 3 + 0] = (uint8_t)((p >> 16) & 0xFFu);
            row_buf[x * 3 + 1] = (uint8_t)((p >> 8) & 0xFFu);
            row_buf[x * 3 + 2] = (uint8_t)(p & 0xFFu);
        }
        fwrite(row_buf, 1, sizeof(row_buf), fp);
    }
    fclose(fp);
    return 1;
}

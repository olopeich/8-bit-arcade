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

static void decode_chars(TrojanVideo *v, const uint8_t *src) {
    /* MAME lwings.cpp: charlayout 8x8 2-bpp, planeoff = { 0, 4 } (opposite of Black Tiger!) */
    static const uint32_t planeoff[2] = { 0u, 4u };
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

static void decode_bg1(TrojanVideo *v, const uint8_t *src) {
    /* MAME lwings.cpp: bg1 tilelayout 16x16 4-bpp, 2048 tiles */
    static const uint32_t planeoff[4] = {
        3u * 65536u * 8u, 2u * 65536u * 8u, 1u * 65536u * 8u, 0u
    };
    static const uint32_t xoff[16] = {
        0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u,
        128u, 129u, 130u, 131u, 132u, 133u, 134u, 135u
    };

    for (uint32_t code = 0; code < 2048u; code++) {
        uint32_t base = code * (32u * 8u);
        for (uint32_t y = 0; y < 16u; y++) {
            uint32_t yoff = y * 8u;
            for (uint32_t x = 0; x < 16u; x++) {
                uint8_t p = 0u;
                for (uint32_t pl = 0; pl < 4u; pl++) {
                    if (readbit(src, base + planeoff[pl] + yoff + xoff[x])) {
                        p |= (uint8_t)(1u << (3u - pl));
                    }
                }
                v->bg1[code][y][x] = p;
            }
        }
    }
}

static void decode_sprites(TrojanVideo *v, const uint8_t *src) {
    /* MAME lwings.cpp: spritelayout 16x16 4-bpp, 2048 sprites, planeoff = { 0x20000*8+4, 0x20000*8, 4, 0 } */
    static const uint32_t planeoff[4] = {
        0x20000u * 8u + 4u, 0x20000u * 8u, 4u, 0u
    };
    static const uint32_t xoff[16] = {
        0u, 1u, 2u, 3u, 8u, 9u, 10u, 11u,
        256u, 257u, 258u, 259u, 264u, 265u, 266u, 267u
    };

    for (uint32_t code = 0; code < 2048u; code++) {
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

static void decode_bg2(TrojanVideo *v, const uint8_t *src) {
    /* MAME lwings.cpp: bg2 tilelayout 16x16 4-bpp, 512 tiles, planeoff = { 0x8000*8+0, 0x8000*8+4, 0, 4 } */
    static const uint32_t planeoff[4] = {
        0x8000u * 8u + 0u, 0x8000u * 8u + 4u, 0u, 4u
    };
    static const uint32_t xoff[16] = {
        0u, 1u, 2u, 3u, 8u, 9u, 10u, 11u,
        256u, 257u, 258u, 259u, 264u, 265u, 266u, 267u
    };

    for (uint32_t code = 0; code < 512u; code++) {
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
                v->bg2[code][y][x] = p;
            }
        }
    }
}

int trojan_video_load_roms(TrojanVideo *v, const char *rom_dir) {
    static uint8_t gfx1_rom[0x04000];
    static uint8_t gfx2_rom[0x40000];
    static uint8_t gfx3_rom[0x40000];
    static uint8_t gfx4_rom[0x10000];

    memset(v, 0, sizeof(*v));

    if (!load_exact(rom_dir, "tb_03.8k", gfx1_rom, 0x04000)) return 0;

    if (!load_exact(rom_dir, "tb_13.6b", &gfx2_rom[0x00000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_09.6a", &gfx2_rom[0x08000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_12.4b", &gfx2_rom[0x10000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_08.4a", &gfx2_rom[0x18000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_11.3b", &gfx2_rom[0x20000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_07.3a", &gfx2_rom[0x28000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_14.8b", &gfx2_rom[0x30000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_10.8a", &gfx2_rom[0x38000], 0x8000)) return 0;

    if (!load_exact(rom_dir, "tb_18.7l", &gfx3_rom[0x00000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_16.3l", &gfx3_rom[0x08000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_17.5l", &gfx3_rom[0x10000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_15.2l", &gfx3_rom[0x18000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_22.7n", &gfx3_rom[0x20000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_20.3n", &gfx3_rom[0x28000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_21.5n", &gfx3_rom[0x30000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_19.2n", &gfx3_rom[0x38000], 0x8000)) return 0;

    if (!load_exact(rom_dir, "tb_25.15n", &gfx4_rom[0x00000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "tb_24.13n", &gfx4_rom[0x08000], 0x8000)) return 0;

    if (!load_exact(rom_dir, "tb_23.9n", v->bg2_map, 0x08000)) return 0;

    decode_chars(v, gfx1_rom);
    decode_bg1(v, gfx2_rom);
    decode_sprites(v, gfx3_rom);
    decode_bg2(v, gfx4_rom);
    return 1;
}

static void update_palette(TrojanVideo *v, const Z80CPU *cpu) {
    /* RGBx_444: 0xF000..0xF3FF = ext (RRRRGGGG), 0xF400..0xF7FF = base (BBBBxxxx) */
    const uint8_t *pal_ext  = &cpu->mem[0xF000];
    const uint8_t *pal_base = &cpu->mem[0xF400];
    for (int i = 0; i < 1024; i++) {
        uint8_t ext  = pal_ext[i];
        uint8_t base = pal_base[i];
        uint32_t r = (uint32_t)((ext >> 4) & 0x0Fu) * 17u;
        uint32_t g = (uint32_t)(ext & 0x0Fu) * 17u;
        uint32_t b = (uint32_t)((base >> 4) & 0x0Fu) * 17u;
        v->palette[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
}

static void draw_bg2(TrojanVideo *v, const TrojanHW *hw) {
    int scroll_x = (int)hw->bg2_scrollx;
    uint32_t img_off = (uint32_t)hw->bg2_image * 0x20u;
    int flip = hw->flip_screen ? 1 : 0;

    for (int fy = 0; fy < TROJAN_FB_H; fy++) {
        int sy = 8 + fy;
        int my = flip ? (255 - sy) : sy;
        int row = (my >> 4) & 15;
        int ty  = my & 15;
        uint32_t *dst_row = &v->fb[fy * TROJAN_FB_W];

        for (int fx = 0; fx < TROJAN_FB_W; fx++) {
            int rx = flip ? (255 - fx) : fx;
            int mx = (rx + scroll_x) & 511;
            int col = mx >> 4;
            int tx  = mx & 15;

            uint32_t map_off = (((uint32_t)row * 0x800u) | ((uint32_t)col * 2u)) + img_off;
            map_off &= 0x7FFFu;
            uint8_t lo   = v->bg2_map[map_off];
            uint8_t attr = v->bg2_map[(map_off + 1u) & 0x7FFFu];
            uint32_t code  = ((uint32_t)lo | ((uint32_t)(attr & 0x80u) << 1)) & 511u;
            uint32_t color = (uint32_t)(attr & 7u);
            int src_x = (attr & 0x10u) ? (15 - tx) : tx;
            int src_y = (attr & 0x20u) ? (15 - ty) : ty;

            uint8_t pen = v->bg2[code][src_y][src_x];
            dst_row[fx] = v->palette[color * 16u + pen];
        }
    }
}

static void draw_bg1(TrojanVideo *v, const Z80CPU *cpu, const TrojanHW *hw, int layer0) {
    /* BG1: 32x32 tiles (512x512 px), TILEMAP_SCAN_COLS (tile_index = col * 32 + row)
     * Transmasks (lwings.cpp:269-270):
     *   group 0: LAYER0 masks 0xFFFF (none), LAYER1 masks 0x0001 (pens 1..15)
     *   group 1: LAYER0 masks 0xF07F (pens 7..11), LAYER1 masks 0x0F81 (pens 1..6, 12..15)
     */
    const uint8_t *bg1_vram = &cpu->mem[0xE800];
    int scroll_x = (int)((uint32_t)hw->scroll_x[0] | ((uint32_t)hw->scroll_x[1] << 8)) & 511;
    int scroll_y = (int)((uint32_t)hw->scroll_y[0] | ((uint32_t)hw->scroll_y[1] << 8)) & 511;
    int flip = hw->flip_screen ? 1 : 0;

    for (int fy = 0; fy < TROJAN_FB_H; fy++) {
        int sy = 8 + fy;
        int ry = flip ? (255 - sy) : sy;
        int my = (ry + scroll_y) & 511;
        int row = my >> 4;
        int ty  = my & 15;
        uint32_t *dst_row = &v->fb[fy * TROJAN_FB_W];

        for (int fx = 0; fx < TROJAN_FB_W; fx++) {
            int rx = flip ? (255 - fx) : fx;
            int mx = (rx + scroll_x) & 511;
            int col = mx >> 4;
            int tx  = mx & 15;

            uint32_t idx  = (uint32_t)(col * 32 + row);
            uint8_t  lo   = bg1_vram[idx];
            uint8_t  attr = bg1_vram[idx + 0x400u];
            uint32_t group = (uint32_t)((attr & 0x08u) >> 3);

            if (layer0 && !group) {
                continue;
            }

            uint32_t code  = ((uint32_t)lo | ((uint32_t)(attr & 0xE0u) << 3)) & 2047u;
            uint32_t color = (uint32_t)(attr & 7u);
            int src_x = (attr & 0x10u) ? (15 - tx) : tx;

            uint8_t pen = v->bg1[code][ty][src_x];
            if (pen == 0u) {
                continue;
            }
            if (layer0) {
                if (((1u << pen) & 0x0F80u) == 0u) {
                    continue;
                }
            } else {
                if (group && ((1u << pen) & 0x0F80u) != 0u) {
                    continue;
                }
            }
            dst_row[fx] = v->palette[256u + color * 16u + pen];
        }
    }
}

static void draw_sprites(TrojanVideo *v, const TrojanHW *hw) {
    /* 96 sprites (384 bytes), palette base 640, pen 15 transparent.
     * Trojan defaults flipy = 1 (lwings.cpp:352).
     */
    const uint8_t *spr = hw->spr_buf;
    int flip = hw->flip_screen ? 1 : 0;

    for (int offs = 380; offs >= 0; offs -= 4) {
        uint8_t s0 = spr[offs];
        uint8_t s1 = spr[offs + 1];
        uint8_t s2 = spr[offs + 2];
        uint8_t s3 = spr[offs + 3];

        uint32_t code = (uint32_t)s0
                      | (((uint32_t)(s1 & 0x80u) << 3)
                       | ((uint32_t)(s1 & 0x20u) << 4)
                       | ((uint32_t)(s1 & 0x40u) << 2));
        code &= 2047u;
        uint32_t color = (uint32_t)((s1 & 0x0Eu) >> 1);
        int sx = (int)s3 - 0x100 * (s1 & 0x01);
        int sy = (int)s2;
        if (sy > 0xF8) {
            sy -= 0x100;
        }
        int fx = (s1 & 0x10u) != 0u;
        int fy = 1;

        if (flip) {
            sx = 240 - sx;
            sy = 240 - sy;
            fx = !fx;
            fy = !fy;
        }

        uint32_t pal_base = 640u + color * 16u;
        for (int py = 0; py < 16; py++) {
            int dy = sy + py;
            if (dy < 8 || dy >= 248) {
                continue;
            }
            int fb_y = dy - 8;
            int src_y = fy ? (15 - py) : py;
            uint32_t *dst_row = &v->fb[fb_y * TROJAN_FB_W];

            for (int px = 0; px < 16; px++) {
                int dx = sx + px;
                if (dx < 0 || dx >= TROJAN_FB_W) {
                    continue;
                }
                int src_x = fx ? (15 - px) : px;
                uint8_t pen = v->sprites[code][src_y][src_x];
                if (pen != 15u) {
                    dst_row[dx] = v->palette[pal_base + pen];
                }
            }
        }
    }
}

static void draw_fg_layer(TrojanVideo *v, const Z80CPU *cpu, const TrojanHW *hw) {
    /* FG chars: 32x32 tiles (256x256 px), palette base 768, pen 3 transparent */
    const uint8_t *fg_vram = &cpu->mem[0xE000];
    int flip = hw->flip_screen ? 1 : 0;

    for (int fy = 0; fy < TROJAN_FB_H; fy++) {
        int sy = 8 + fy;
        int ry = flip ? (255 - sy) : sy;
        int row = ry >> 3;
        int ty  = ry & 7;
        uint32_t *dst_row = &v->fb[fy * TROJAN_FB_W];

        for (int fx = 0; fx < TROJAN_FB_W; fx++) {
            int rx = flip ? (255 - fx) : fx;
            int col = rx >> 3;
            int tx  = rx & 7;

            uint32_t idx  = (uint32_t)(row * 32 + col);
            uint8_t  lo   = fg_vram[idx];
            uint8_t  attr = fg_vram[idx + 0x400u];
            uint32_t code  = ((uint32_t)lo | ((uint32_t)(attr & 0xC0u) << 2)) & 1023u;
            uint32_t color = (uint32_t)(attr & 0x0Fu);
            int src_x = (attr & 0x10u) ? (7 - tx) : tx;
            int src_y = (attr & 0x20u) ? (7 - ty) : ty;

            uint8_t pen = v->chars[code][src_y][src_x];
            if (pen != 3u) {
                dst_row[fx] = v->palette[768u + color * 4u + pen];
            }
        }
    }
}

void trojan_video_render_frame(TrojanVideo *v, const Z80CPU *cpu, const TrojanHW *hw) {
    update_palette(v, cpu);
    draw_bg2(v, hw);
    draw_bg1(v, cpu, hw, 0);
    draw_sprites(v, hw);
    draw_bg1(v, cpu, hw, 1);
    draw_fg_layer(v, cpu, hw);
}

int trojan_video_save_ppm(const TrojanVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", TROJAN_FB_W, TROJAN_FB_H);
    uint8_t row_buf[TROJAN_FB_W * 3];
    for (int y = 0; y < TROJAN_FB_H; y++) {
        const uint32_t *src = &v->fb[y * TROJAN_FB_W];
        for (int x = 0; x < TROJAN_FB_W; x++) {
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

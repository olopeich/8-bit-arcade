#include "video.h"

#include <stdio.h>
#include <stdlib.h>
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

static void decode_chars(VigilantVideo *v, const uint8_t *raw) {
    /* text_layout (vigilant.cpp:1113-1121):
     *   8x8, 4096 tiles, 4 bpp, planes {0x10000, 0x10000+4, 0, 4}
     *   xoffsets {0,1,2,3, 64+0..3}, stride 16 bytes
     */
    for (int t = 0; t < 4096; t++) {
        int base = t * 16;
        for (int y = 0; y < 8; y++) {
            uint8_t hi_l = raw[0x10000 + base + y];
            uint8_t hi_r = raw[0x10000 + base + 8 + y];
            uint8_t lo_l = raw[0x00000 + base + y];
            uint8_t lo_r = raw[0x00000 + base + 8 + y];
            for (int x = 0; x < 4; x++) {
                int s_hi = 7 - x;
                int s_lo = 3 - x;
                v->chars[t][y][x] = (uint8_t)(
                    (((hi_l >> s_hi) & 1u) << 3) |
                    (((hi_l >> s_lo) & 1u) << 2) |
                    (((lo_l >> s_hi) & 1u) << 1) |
                    (((lo_l >> s_lo) & 1u) << 0)
                );
                v->chars[t][y][x + 4] = (uint8_t)(
                    (((hi_r >> s_hi) & 1u) << 3) |
                    (((hi_r >> s_lo) & 1u) << 2) |
                    (((lo_r >> s_hi) & 1u) << 1) |
                    (((lo_r >> s_lo) & 1u) << 0)
                );
            }
        }
    }
}

static void decode_sprites(VigilantVideo *v, const uint8_t *raw) {
    /* sprite_layout (vigilant.cpp:1123-1142):
     *   16x16, 4096 sprites, 4 bpp, planes {0x40000, 0x40000+4, 0, 4}
     *   4 column groups at +0x00, +0x10, +0x20, +0x30; stride 64 bytes
     */
    for (int s = 0; s < 4096; s++) {
        int base = s * 64;
        for (int y = 0; y < 16; y++) {
            for (int g = 0; g < 4; g++) {
                int off = base + g * 16 + y;
                uint8_t hi = raw[0x40000 + off];
                uint8_t lo = raw[0x00000 + off];
                for (int x = 0; x < 4; x++) {
                    int s_hi = 7 - x;
                    int s_lo = 3 - x;
                    v->sprites[s][y][g * 4 + x] = (uint8_t)(
                        (((hi >> s_hi) & 1u) << 3) |
                        (((hi >> s_lo) & 1u) << 2) |
                        (((lo >> s_hi) & 1u) << 1) |
                        (((lo >> s_lo) & 1u) << 0)
                    );
                }
            }
        }
    }
}

static void decode_bg(VigilantVideo *v, const uint8_t *raw) {
    /* back_layout + update_background (vigilant.cpp:218-239, 1165-1176):
     *   4 pages x 256 rows x 16 tiles/row of 32x1 px (16 bytes/tile)
     *   planes {0,2,4,6}; pixel 2*bx uses bits {6,4,2,0}, pixel 2*bx+1 uses bits {7,5,3,1}
     */
    int charcode = 0;
    for (int page = 0; page < 4; page++) {
        for (int row = 0; row < 256; row++) {
            uint8_t half_off = (row >= 128) ? 16u : 0u;
            uint8_t *dst_row = &v->bg_bitmap[row][page * 512];
            for (int col = 0; col < 512; col += 32) {
                const uint8_t *src = &raw[charcode * 16];
                for (int bx = 0; bx < 16; bx++) {
                    uint8_t b = src[bx];
                    uint8_t p_even = (uint8_t)(
                        (((b >> 6) & 1u) << 3) |
                        (((b >> 4) & 1u) << 2) |
                        (((b >> 2) & 1u) << 1) |
                        (((b >> 0) & 1u) << 0)
                    );
                    uint8_t p_odd = (uint8_t)(
                        (((b >> 7) & 1u) << 3) |
                        (((b >> 5) & 1u) << 2) |
                        (((b >> 3) & 1u) << 1) |
                        (((b >> 1) & 1u) << 0)
                    );
                    dst_row[col + bx * 2 + 0] = (uint8_t)(p_even | half_off);
                    dst_row[col + bx * 2 + 1] = (uint8_t)(p_odd  | half_off);
                }
                charcode++;
            }
        }
    }
}

int vigilant_video_load_roms(VigilantVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));

    uint8_t *chars = (uint8_t *)malloc(0x20000);
    if (!chars) return 0;
    int ok = load_exact(rom_dir, "f05_c08.bin", chars + 0x00000, 0x10000) &&
             load_exact(rom_dir, "h05_c09.bin", chars + 0x10000, 0x10000);
    if (ok) decode_chars(v, chars);
    free(chars);
    if (!ok) return 0;

    uint8_t *sprites = (uint8_t *)malloc(0x80000);
    if (!sprites) return 0;
    ok = load_exact(rom_dir, "n07_c12.bin", sprites + 0x00000, 0x10000) &&
         load_exact(rom_dir, "k07_c10.bin", sprites + 0x10000, 0x10000) &&
         load_exact(rom_dir, "o07_c13.bin", sprites + 0x20000, 0x10000) &&
         load_exact(rom_dir, "l07_c11.bin", sprites + 0x30000, 0x10000) &&
         load_exact(rom_dir, "t07_c16.bin", sprites + 0x40000, 0x10000) &&
         load_exact(rom_dir, "p07_c14.bin", sprites + 0x50000, 0x10000) &&
         load_exact(rom_dir, "v07_c17.bin", sprites + 0x60000, 0x10000) &&
         load_exact(rom_dir, "s07_c15.bin", sprites + 0x70000, 0x10000);
    if (ok) decode_sprites(v, sprites);
    free(sprites);
    if (!ok) return 0;

    uint8_t *bgtiles = (uint8_t *)calloc(1, 0x40000);
    if (!bgtiles) return 0;
    ok = load_exact(rom_dir, "d01_c05.bin", bgtiles + 0x00000, 0x10000) &&
         load_exact(rom_dir, "e01_c06.bin", bgtiles + 0x10000, 0x10000) &&
         load_exact(rom_dir, "f01_c07.bin", bgtiles + 0x20000, 0x10000);
    if (ok) decode_bg(v, bgtiles);
    free(bgtiles);
    return ok;
}

static inline uint32_t pal_rgb(const uint8_t *pal_ram, int bank_off, int idx) {
    uint32_t r = ((uint32_t)pal_ram[bank_off + 0x000 + idx] << 3) & 0xFFu;
    uint32_t g = ((uint32_t)pal_ram[bank_off + 0x100 + idx] << 3) & 0xFFu;
    uint32_t b = ((uint32_t)pal_ram[bank_off + 0x200 + idx] << 3) & 0xFFu;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static void draw_foreground(VigilantVideo *v, const uint8_t *vram, const uint32_t *fg_pal,
                            const VigilantHW *hw, int priority, int opaque) {
    const int scroll = -((int)hw->horiz_scroll_low + (int)hw->horiz_scroll_high);

    for (int offs = 0; offs < 0x1000; offs += 2) {
        int sy = 8 * ((offs >> 1) >> 6);
        int sx = 8 * ((offs >> 1) & 63);
        uint8_t attr = vram[offs + 1];
        int color = attr & 0x0F;
        int tile  = vram[offs] | ((attr & 0xF0) << 4);
        const uint32_t *pal = &fg_pal[color * 16];

        if (priority) {
            if ((color & 0x0C) != 0x0C || sy < 48) {
                continue;
            }
            sx = (sx + scroll) & 0x1FF;
            int vx = sx - 128;
            if (vx <= -8 || vx >= VIGILANT_FB_W) continue;
            for (int y = 0; y < 8; y++) {
                int dy = sy + y;
                if (dy < 48 || dy >= VIGILANT_FB_H) continue;
                uint32_t *dst = &v->fb[dy * VIGILANT_FB_W];
                const uint8_t *trow = v->chars[tile][y];
                for (int x = 0; x < 8; x++) {
                    int dx = vx + x;
                    if ((unsigned)dx >= (unsigned)VIGILANT_FB_W) continue;
                    uint8_t pen = trow[x];
                    /* transmask(..., 0x00FF): pens 0..7 transparent, 8..15 mask sprites */
                    if (pen >= 8u) {
                        dst[dx] = pal[pen];
                    }
                }
            }
        } else {
            if (sy >= 48) {
                sx = (sx + scroll) & 0x1FF;
            }
            int vx = sx - 128;
            if (vx <= -8 || vx >= VIGILANT_FB_W) continue;
            int is_opaque = (opaque || color >= 4) ? 1 : 0;
            for (int y = 0; y < 8; y++) {
                int dy = sy + y;
                if ((unsigned)dy >= (unsigned)VIGILANT_FB_H) continue;
                uint32_t *dst = &v->fb[dy * VIGILANT_FB_W];
                const uint8_t *trow = v->chars[tile][y];
                for (int x = 0; x < 8; x++) {
                    int dx = vx + x;
                    if ((unsigned)dx >= (unsigned)VIGILANT_FB_W) continue;
                    uint8_t pen = trow[x];
                    if (is_opaque || pen != 0u) {
                        dst[dx] = pal[pen];
                    }
                }
            }
        }
    }
}

static void draw_sprites(VigilantVideo *v, const uint8_t *spr, const uint32_t *spr_pal) {
    /* Clipped to bottomvisiblearea: x_world = 128..383 (vx = 0..255), y = 48..255 */
    for (int offs = 0; offs < 0xC0; offs += 8) {
        int code  = spr[offs + 4] | ((spr[offs + 5] & 0x0F) << 8);
        int color = spr[offs + 0] & 0x0F;
        int sx    = spr[offs + 6] | ((spr[offs + 7] & 0x01) << 8);
        int sy    = 256 + 128 - (spr[offs + 2] | ((spr[offs + 3] & 0x01) << 8));
        int flipx = (spr[offs + 5] & 0x40) ? 15 : 0;
        int flipy = (spr[offs + 5] & 0x80) ? 1 : 0;
        int h     = 1 << ((spr[offs + 5] & 0x30) >> 4);
        sy -= 16 * h;
        code &= ~(h - 1);

        int vx = sx - 128;
        if (vx <= -16 || vx >= VIGILANT_FB_W) continue;
        const uint32_t *pal = &spr_pal[color * 16];

        for (int tile_y = 0; tile_y < h; tile_y++) {
            int c = flipy ? (code + h - 1 - tile_y) : (code + tile_y);
            int base_y = sy + 16 * tile_y;
            if (base_y + 16 <= 48 || base_y >= VIGILANT_FB_H) continue;

            for (int y = 0; y < 16; y++) {
                int dy = base_y + y;
                if (dy < 48 || dy >= VIGILANT_FB_H) continue;
                int src_y = flipy ? (15 - y) : y;
                const uint8_t *srow = v->sprites[c & 0x0FFF][src_y];
                uint32_t *dst = &v->fb[dy * VIGILANT_FB_W];
                for (int x = 0; x < 16; x++) {
                    int dx = vx + x;
                    if ((unsigned)dx >= (unsigned)VIGILANT_FB_W) continue;
                    uint8_t pen = srow[x ^ flipx];
                    if (pen != 0u) {
                        dst[dx] = pal[pen];
                    }
                }
            }
        }
    }
}

void vigilant_video_render_frame(VigilantVideo *v, const Z80CPU *cpu, const VigilantHW *hw) {
    const uint8_t *pal_ram = &cpu->mem[0xC800];
    const uint8_t *vram    = &cpu->mem[0xD000];
    const uint8_t *spr     = &cpu->mem[0xC020];

    uint32_t spr_pal[256];
    uint32_t fg_pal[256];
    uint32_t bg_pal[32];

    for (int i = 0; i < 256; i++) {
        spr_pal[i] = pal_rgb(pal_ram, 0x000, i);
        fg_pal[i]  = pal_rgb(pal_ram, 0x400, i);
    }

    int rear_off = 16 * (int)hw->rear_color;
    for (int i = 0; i < 16; i++) {
        bg_pal[i]      = pal_rgb(pal_ram, 0x400, (rear_off + i) & 0xFF);
        bg_pal[16 + i] = pal_rgb(pal_ram, 0x400, (rear_off + 32 + i) & 0xFF);
    }

    /* Pass 1: Panoramic rear background (if enabled) */
    if (!hw->rear_disable) {
        int scrollx = 0x17A + 128 - ((int)hw->rear_horiz_scroll_low + (int)hw->rear_horiz_scroll_high);
        for (int y = 48; y < VIGILANT_FB_H; y++) {
            const uint8_t *brow = v->bg_bitmap[y];
            uint32_t *dst = &v->fb[y * VIGILANT_FB_W];
            for (int x = 0; x < VIGILANT_FB_W; x++) {
                int src_x = ((128 + x) - scrollx) & 2047;
                dst[x] = bg_pal[brow[src_x]];
            }
        }
    }

    /* Pass 2: Low-priority foreground tiles (opaque if rear_disable) */
    draw_foreground(v, vram, fg_pal, hw, 0, hw->rear_disable ? 1 : 0);

    /* Pass 3: Sprites (y = 48..255) */
    draw_sprites(v, spr, spr_pal);

    /* Pass 4: High-priority foreground tile mask (color & 0x0C == 0x0C, pen >= 8) */
    draw_foreground(v, vram, fg_pal, hw, 1, 0);
}

int vigilant_video_save_ppm(const VigilantVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return 0;
    fprintf(fp, "P6\n%d %d\n255\n", VIGILANT_FB_W, VIGILANT_FB_H);
    uint8_t line[VIGILANT_FB_W * 3];
    for (int y = 0; y < VIGILANT_FB_H; y++) {
        const uint32_t *src = &v->fb[y * VIGILANT_FB_W];
        for (int x = 0; x < VIGILANT_FB_W; x++) {
            uint32_t c = src[x];
            line[x * 3 + 0] = (uint8_t)((c >> 16) & 0xFFu);
            line[x * 3 + 1] = (uint8_t)((c >> 8) & 0xFFu);
            line[x * 3 + 2] = (uint8_t)(c & 0xFFu);
        }
        fwrite(line, 1, sizeof(line), fp);
    }
    fclose(fp);
    return 1;
}

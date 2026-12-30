#include "video.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Clean-room Rygar (Tecmo 1986) video renderer (BSD-3-Clause).
 * Reference specification: MAME src/mame/tecmo/tecmo.cpp and src/mame/shared/tecmo_spr.cpp.
 */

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

static void decode_8x8_packed_msb(uint8_t (*dst)[8][8], const uint8_t *src, uint32_t count) {
    /* MAME gfx_8x8x4_packed_msb: 32 bytes/tile, hi nibble = even x, lo nibble = odd x */
    for (uint32_t code = 0u; code < count; code++) {
        const uint8_t *tile = src + code * 32u;
        for (uint32_t y = 0u; y < 8u; y++) {
            for (uint32_t x = 0u; x < 4u; x++) {
                uint8_t b = tile[y * 4u + x];
                dst[code][y][x * 2u]      = (uint8_t)(b >> 4);
                dst[code][y][x * 2u + 1u] = (uint8_t)(b & 0x0Fu);
            }
        }
    }
}

static void decode_16x16_row_2x2_packed_msb(uint8_t (*dst)[16][16], const uint8_t *src, uint32_t count) {
    /* MAME gfx_8x8x4_row_2x2_group_packed_msb (emu/video/generic.cpp:150-159):
     * 128 bytes/tile = four 8x8x4 packed-MSB quadrants in row-major order (TL, TR, BL, BR).
     */
    for (uint32_t code = 0u; code < count; code++) {
        const uint8_t *tile = src + code * 128u;
        for (uint32_t qy = 0u; qy < 2u; qy++) {
            for (uint32_t qx = 0u; qx < 2u; qx++) {
                const uint8_t *q = tile + (qy * 2u + qx) * 32u;
                for (uint32_t y = 0u; y < 8u; y++) {
                    for (uint32_t x = 0u; x < 4u; x++) {
                        uint8_t b = q[y * 4u + x];
                        dst[code][qy * 8u + y][qx * 8u + x * 2u]      = (uint8_t)(b >> 4);
                        dst[code][qy * 8u + y][qx * 8u + x * 2u + 1u] = (uint8_t)(b & 0x0Fu);
                    }
                }
            }
        }
    }
}

int rygar_video_load_roms(RygarVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));

    uint8_t *buf = (uint8_t *)malloc(0x20000u);
    if (!buf) {
        return 0;
    }

    int ok = 1;
    if (ok) ok = load_exact(rom_dir, "cpu_8k.bin", buf, 0x8000u);
    if (ok) decode_8x8_packed_msb(v->tx_tiles, buf, 1024u);

    if (ok) {
        ok = load_exact(rom_dir, "vid_6k.bin", buf + 0x00000u, 0x8000u)
          && load_exact(rom_dir, "vid_6j.bin", buf + 0x08000u, 0x8000u)
          && load_exact(rom_dir, "vid_6h.bin", buf + 0x10000u, 0x8000u)
          && load_exact(rom_dir, "vid_6g.bin", buf + 0x18000u, 0x8000u);
        if (ok) decode_8x8_packed_msb(v->spr_tiles, buf, 4096u);
    }

    if (ok) {
        ok = load_exact(rom_dir, "vid_6p.bin", buf + 0x00000u, 0x8000u)
          && load_exact(rom_dir, "vid_6o.bin", buf + 0x08000u, 0x8000u)
          && load_exact(rom_dir, "vid_6n.bin", buf + 0x10000u, 0x8000u)
          && load_exact(rom_dir, "vid_6l.bin", buf + 0x18000u, 0x8000u);
        if (ok) decode_16x16_row_2x2_packed_msb(v->fg_tiles, buf, 1024u);
    }

    if (ok) {
        ok = load_exact(rom_dir, "vid_6f.bin", buf + 0x00000u, 0x8000u)
          && load_exact(rom_dir, "vid_6e.bin", buf + 0x08000u, 0x8000u)
          && load_exact(rom_dir, "vid_6c.bin", buf + 0x10000u, 0x8000u)
          && load_exact(rom_dir, "vid_6b.bin", buf + 0x18000u, 0x8000u);
        if (ok) decode_16x16_row_2x2_packed_msb(v->bg_tiles, buf, 1024u);
    }

    free(buf);
    return ok;
}

static void update_palette(RygarVideo *v, const uint8_t *palram) {
    /* MAME tecmo.cpp:1203: xBRG_444 big-endian, 1024 colors */
    for (uint32_t i = 0u; i < 1024u; i++) {
        uint8_t hi = palram[i * 2u];
        uint8_t lo = palram[i * 2u + 1u];
        uint32_t b = (uint32_t)(hi & 0x0Fu) * 0x11u;
        uint32_t r = (uint32_t)((lo >> 4) & 0x0Fu) * 0x11u;
        uint32_t g = (uint32_t)(lo & 0x0Fu) * 0x11u;
        v->pal[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
}

static void draw_16x16_layer(
    RygarVideo *v,
    const uint8_t *vram,
    const uint8_t (*tiles)[16][16],
    uint32_t pal_base,
    uint8_t pri_bit,
    const uint16_t *line_sx,
    const uint8_t *line_sy,
    int flip
) {
    for (int fby = 0; fby < RYGAR_FB_H; fby++) {
        int sy = fby + (int)RYGAR_VIS_Y_START;
        int sx_reg = (int)line_sx[fby];
        int sy_reg = (int)line_sy[fby];
        int map_y = flip ? ((255 - sy + sy_reg) & 0xFF) : ((sy + sy_reg) & 0xFF);
        int ty = map_y >> 4;
        int py = map_y & 15;
        int row_off = ty * 32;
        uint32_t *fb_row = &v->fb[fby * RYGAR_FB_W];
        uint8_t *pr_row = &v->prio[fby * RYGAR_FB_W];

        /* MAME: set_scrolldx(-48, 256 + 48) -> map_x = screen_x + scrollx - dx
         * Unflipped: map_x = (fbx + sx_reg + 48) & 0x1FF
         * Flipped:   map_x = (512 - (256 - 512 - ((256 + 48) - sx_reg)) - 1 - fbx)
         */
        int base_x = flip ? (255 + sx_reg - (256 + 48)) : (sx_reg + 48);
        for (int fbx = 0; fbx < RYGAR_FB_W; fbx++) {
            int map_x = (flip ? (base_x - fbx) : (base_x + fbx)) & 0x1FF;
            int idx = row_off + (map_x >> 4);
            uint8_t attr = vram[idx + 0x200];
            uint32_t code = (uint32_t)vram[idx] | (((uint32_t)(attr & 0x07u)) << 8);
            if (code >= 1024u) {
                continue;
            }
            uint8_t pen = tiles[code][py][map_x & 15];
            if (pen != 0u) {
                uint32_t color = (uint32_t)(attr >> 4);
                fb_row[fbx] = v->pal[pal_base + color * 16u + pen];
                pr_row[fbx] |= pri_bit;
            }
        }
    }
}

static void draw_tx_layer(RygarVideo *v, const uint8_t *txram, int flip) {
    for (int fby = 0; fby < RYGAR_FB_H; fby++) {
        int sy = fby + (int)RYGAR_VIS_Y_START;
        int map_y = flip ? (255 - sy) : sy;
        int ty = (map_y >> 3) & 31;
        int py = map_y & 7;
        int row_off = ty * 32;
        uint32_t *fb_row = &v->fb[fby * RYGAR_FB_W];
        uint8_t *pr_row = &v->prio[fby * RYGAR_FB_W];

        for (int fbx = 0; fbx < RYGAR_FB_W; fbx++) {
            int map_x = flip ? (255 - fbx) : fbx;
            int idx = row_off + ((map_x >> 3) & 31);
            uint8_t attr = txram[idx + 0x400];
            uint32_t code = (uint32_t)txram[idx] | (((uint32_t)(attr & 0x03u)) << 8);
            uint8_t pen = v->tx_tiles[code & 0x3FFu][py][map_x & 7];
            if (pen != 0u) {
                uint32_t color = (uint32_t)(attr >> 4);
                fb_row[fbx] = v->pal[256u + color * 16u + pen];
                pr_row[fbx] |= 4u;
            }
        }
    }
}

static uint32_t spr_pri_mask(uint8_t pri) {
    /* MAME tecmo.cpp:259-270: bg=1, fg=2, text=4 */
    switch (pri & 3u) {
        case 1u:  return 0xF0u;
        case 2u:  return 0xF0u | 0xCCu;
        case 3u:  return 0xF0u | 0xCCu | 0xAAu;
        default:  return 0x00u;
    }
}

static void draw_sprites(RygarVideo *v, const uint8_t *sprram, int flip_screen) {
    /* MAME shared/tecmo_spr.cpp:35-45 & 201-250 (video_type = 0 for Rygar) */
    static const uint8_t s_layout[8][8] = {
        {  0,  1,  4,  5, 16, 17, 20, 21 },
        {  2,  3,  6,  7, 18, 19, 22, 23 },
        {  8,  9, 12, 13, 24, 25, 28, 29 },
        { 10, 11, 14, 15, 26, 27, 30, 31 },
        { 32, 33, 36, 37, 48, 49, 52, 53 },
        { 34, 35, 38, 39, 50, 51, 54, 55 },
        { 40, 41, 44, 45, 56, 57, 60, 61 },
        { 42, 43, 46, 47, 58, 59, 62, 63 }
    };

    for (int offs = 0x7F8; offs >= 0; offs -= 8) {
        uint8_t bank = sprram[offs + 0];
        if ((bank & 0x04u) == 0u) {
            continue;
        }
        uint8_t flags = sprram[offs + 3];
        uint32_t pmask = spr_pri_mask((uint8_t)(flags >> 6));
        uint8_t which = sprram[offs + 1];
        uint8_t sz_code = (uint8_t)(sprram[offs + 2] & 3u);

        uint32_t code = (uint32_t)which + (((uint32_t)(bank & 0xF0u)) << 4);
        code &= ~((1u << (sz_code * 2u)) - 1u);
        int size = 1 << sz_code;

        int xpos = (int)sprram[offs + 5] - ((flags & 0x10u) << 4);
        int ypos = (int)sprram[offs + 4] - ((flags & 0x20u) << 3);
        int flipx = (bank & 0x01u) ? 1 : 0;
        int flipy = (bank & 0x02u) ? 1 : 0;

        if (flip_screen) {
            xpos = 256 - (8 * size) - xpos;
            ypos = 256 - (8 * size) - ypos;
            flipx = !flipx;
            flipy = !flipy;
        }

        uint32_t pal_base = ((uint32_t)(flags & 0x0Fu)) * 16u;

        for (int ty = 0; ty < size; ty++) {
            int sy = ypos + 8 * (flipy ? (size - 1 - ty) : ty);
            if (sy + 8 <= (int)RYGAR_VIS_Y_START || sy >= (int)RYGAR_VIS_Y_END) {
                continue;
            }
            for (int tx = 0; tx < size; tx++) {
                int sx = xpos + 8 * (flipx ? (size - 1 - tx) : tx);
                if (sx + 8 <= 0 || sx >= RYGAR_FB_W) {
                    continue;
                }
                uint32_t tcode = (code + s_layout[ty][tx]) & 0x0FFFu;
                for (int py = 0; py < 8; py++) {
                    int scr_y = sy + py;
                    if (scr_y < (int)RYGAR_VIS_Y_START || scr_y >= (int)RYGAR_VIS_Y_END) {
                        continue;
                    }
                    int fby = scr_y - (int)RYGAR_VIS_Y_START;
                    int src_y = flipy ? (7 - py) : py;
                    uint32_t *fb_row = &v->fb[fby * RYGAR_FB_W];
                    uint8_t *pr_row = &v->prio[fby * RYGAR_FB_W];
                    for (int px = 0; px < 8; px++) {
                        int scr_x = sx + px;
                        if (scr_x < 0 || scr_x >= RYGAR_FB_W) {
                            continue;
                        }
                        int src_x = flipx ? (7 - px) : px;
                        uint8_t pen = v->spr_tiles[tcode][src_y][src_x];
                        if (pen != 0u) {
                            uint8_t dst_pri = pr_row[scr_x];
                            if (((1u << dst_pri) & pmask) == 0u) {
                                fb_row[scr_x] = v->pal[pal_base + pen];
                            }
                        }
                    }
                }
            }
        }
    }
}

void rygar_video_render_frame(RygarVideo *v, const Z80CPU *cpu, const RygarHW *hw) {
    update_palette(v, &cpu->mem[0xE800]);

    uint32_t bg_fill = v->pal[0x100];
    for (int i = 0; i < RYGAR_FB_W * RYGAR_FB_H; i++) {
        v->fb[i] = bg_fill;
    }
    memset(v->prio, 0, sizeof(v->prio));

    int flip = hw->flip_screen ? 1 : 0;
    draw_16x16_layer(v, &cpu->mem[0xDC00], v->bg_tiles, 768u, 1u, hw->line_bg_sx, hw->line_bg_sy, flip);
    draw_16x16_layer(v, &cpu->mem[0xD800], v->fg_tiles, 512u, 2u, hw->line_fg_sx, hw->line_fg_sy, flip);
    draw_tx_layer(v, &cpu->mem[0xD000], flip);
    draw_sprites(v, &cpu->mem[0xE000], flip);
}

int rygar_video_save_ppm(const RygarVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", RYGAR_FB_W, RYGAR_FB_H);
    uint8_t row[RYGAR_FB_W * 3];
    for (int y = 0; y < RYGAR_FB_H; y++) {
        for (int x = 0; x < RYGAR_FB_W; x++) {
            uint32_t c = v->fb[y * RYGAR_FB_W + x];
            row[x * 3 + 0] = (uint8_t)((c >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((c >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(c & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

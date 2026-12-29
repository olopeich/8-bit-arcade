#include "video.h"

#include <stdio.h>
#include <string.h>

/* Clean-room Hyper Dyne Side Arms video renderer (BSD-3-Clause).
 * Reference specification: MAME src/mame/capcom/sidearms.cpp.
 */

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

static void decode_chars(SidearmsVideo *v, const uint8_t *src) {
    /* MAME sidearms.cpp:1049-1057 charlayout (2-bpp 8x8, 1024 chars) */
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

static void decode_tiles_32x32(SidearmsVideo *v, const uint8_t *src) {
    /* MAME sidearms.cpp:1071-1091 tilelayout (4-bpp 32x32, 512 tiles) */
    static const uint32_t planeoff[4] = {
        0x20000u * 8u + 4u, 0x20000u * 8u, 4u, 0u
    };
    static const uint32_t xoff[32] = {
        0u,       1u,       2u,       3u,       8u,       9u,       10u,      11u,
        32u*16u,  32u*16u+1u, 32u*16u+2u, 32u*16u+3u, 32u*16u+8u, 32u*16u+9u, 32u*16u+10u, 32u*16u+11u,
        64u*16u,  64u*16u+1u, 64u*16u+2u, 64u*16u+3u, 64u*16u+8u, 64u*16u+9u, 64u*16u+10u, 64u*16u+11u,
        96u*16u,  96u*16u+1u, 96u*16u+2u, 96u*16u+3u, 96u*16u+8u, 96u*16u+9u, 96u*16u+10u, 96u*16u+11u
    };

    for (uint32_t code = 0; code < 512u; code++) {
        uint32_t base = code * (256u * 8u);
        for (uint32_t y = 0; y < 32u; y++) {
            uint32_t yoff = y * 16u;
            for (uint32_t x = 0; x < 32u; x++) {
                uint8_t p = 0u;
                for (uint32_t pl = 0; pl < 4u; pl++) {
                    if (readbit(src, base + planeoff[pl] + yoff + xoff[x])) {
                        p |= (uint8_t)(1u << (3u - pl));
                    }
                }
                v->tiles[code][y][x] = p;
            }
        }
    }
}

static void decode_sprites_16x16(SidearmsVideo *v, const uint8_t *src) {
    /* MAME sidearms.cpp:1059-1069 spritelayout (4-bpp 16x16, 2048 sprites) */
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

int sidearms_video_load_roms(SidearmsVideo *v, const char *rom_dir) {
    static uint8_t chars_rom[0x04000];
    static uint8_t tiles_rom[0x40000];
    static uint8_t spr_rom[0x40000];

    memset(v, 0, sizeof(*v));

    if (!load_exact(rom_dir, "a_10j.rom", chars_rom, sizeof(chars_rom))) return 0;
    if (!load_exact(rom_dir, "b_03d.rom", v->bgtiles2, sizeof(v->bgtiles2))) return 0;
    if (!load_exact(rom_dir, "b_11j.rom", v->starfield, sizeof(v->starfield))) return 0;

    if (!load_exact(rom_dir, "b_13d.rom", &tiles_rom[0x00000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "b_13e.rom", &tiles_rom[0x08000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "b_13f.rom", &tiles_rom[0x10000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "b_13g.rom", &tiles_rom[0x18000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "b_14d.rom", &tiles_rom[0x20000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "b_14e.rom", &tiles_rom[0x28000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "b_14f.rom", &tiles_rom[0x30000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "b_14g.rom", &tiles_rom[0x38000], 0x8000)) return 0;

    if (!load_exact(rom_dir, "b_11b.rom", &spr_rom[0x00000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "b_13b.rom", &spr_rom[0x08000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "b_11a.rom", &spr_rom[0x10000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "b_13a.rom", &spr_rom[0x18000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "b_12b.rom", &spr_rom[0x20000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "b_14b.rom", &spr_rom[0x28000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "b_12a.rom", &spr_rom[0x30000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "b_14a.rom", &spr_rom[0x38000], 0x8000)) return 0;

    decode_chars(v, chars_rom);
    decode_tiles_32x32(v, tiles_rom);
    decode_sprites_16x16(v, spr_rom);
    return 1;
}

static void update_palette(SidearmsVideo *v, const Z80CPU *cpu) {
    /* MAME sidearms.cpp:1126: xBRG_444 split across 0xC000..0xC3FF (lo) and 0xC400..0xC7FF (ext) */
    const uint8_t *pal_lo = &cpu->mem[0xC000];
    const uint8_t *pal_hi = &cpu->mem[0xC400];
    for (int i = 0; i < 1024; i++) {
        uint8_t lo = pal_lo[i];
        uint8_t hi = pal_hi[i];
        uint32_t r = (uint32_t)((lo >> 4) & 0x0Fu); r = (r << 4) | r;
        uint32_t g = (uint32_t)(lo & 0x0Fu);        g = (g << 4) | g;
        uint32_t b = (uint32_t)(hi & 0x0Fu);        b = (b << 4) | b;
        v->palette[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
}

static inline uint32_t bg_tile_offset(int col, int row) {
    /* MAME sidearms.cpp:341-347 tilemap_scan */
    uint32_t offset = (uint32_t)(((row << 7) + col) << 1);
    return ((offset & 0xF801u) | ((offset & 0x0700u) >> 7) | ((offset & 0x00FEu) << 3)) & 0x7FFFu;
}

static void draw_starfield(SidearmsVideo *v, const SidearmsHW *hw) {
    uint32_t bg0 = v->palette[0];
    for (int i = 0; i < SIDEARMS_FB_W * SIDEARMS_FB_H; i++) {
        v->fb[i] = bg0;
    }
    if (!hw->staron) {
        return;
    }

    uint32_t _hflop_74a_n = hw->hflop_74a_n;
    uint32_t _vcount_191  = hw->vcount_191;
    uint32_t _hcount_191  = hw->hcount_191 & 0xFFu;
    int flip = hw->flipon ? 1 : 0;

    for (int y = 16; y < 240; y++) {
        uint32_t hadd_283 = (_hcount_191 + 64u) & ~0x1Fu;
        uint32_t vadd_283 = _vcount_191 + (uint32_t)y;

        uint32_t idx = (vadd_283 << 4) & 0xFF0u;
        idx |= (_hflop_74a_n ^ (hadd_283 >> 8)) << 3;
        idx |= (hadd_283 >> 5) & 7u;
        uint32_t latch_374 = v->starfield[idx + 0x3000u];

        hadd_283 = _hcount_191 + 63u;
        int dy = flip ? (239 - y) : (y - 16);
        uint32_t *dst_row = &v->fb[dy * SIDEARMS_FB_W];

        for (int x = 64; x < 448; x++) {
            uint32_t prev = hadd_283;
            hadd_283 = _hcount_191 + (uint32_t)(x & 0xFF);
            vadd_283 = _vcount_191 + (uint32_t)y;

            if (!((vadd_283 ^ (uint32_t)(x >> 3)) & 4u)) continue;
            if ((vadd_283 | (hadd_283 >> 1)) & 2u) continue;

            if (!(~prev & 0x1Fu)) {
                idx = (vadd_283 << 4) & 0xFF0u;
                idx |= (_hflop_74a_n ^ (hadd_283 >> 8)) << 3;
                idx |= (hadd_283 >> 5) & 7u;
                latch_374 = v->starfield[idx + 0x3000u];
            }

            if ((~((latch_374 ^ hadd_283) ^ 1u) & 0x1Fu)) continue;

            int dx = flip ? (447 - x) : (x - 64);
            dst_row[dx] = v->palette[(latch_374 >> 5) | 0x378u];
        }
    }
}

static void draw_bg_layer(SidearmsVideo *v, const SidearmsHW *hw) {
    int scrollx = (int)hw->bg_scrollx[0] | (((int)hw->bg_scrollx[1] & 0x0F) << 8);
    int scrolly = (int)hw->bg_scrolly[0] | (((int)hw->bg_scrolly[1] & 0x0F) << 8);
    int flip = hw->flipon ? 1 : 0;

    for (int sy = 0; sy < SIDEARMS_FB_H; sy++) {
        int by = flip ? (255 - (16 + sy)) : (16 + sy);
        int my = (by + scrolly) & 0x0FFF;
        int row = my >> 5;
        int py_base = my & 31;
        uint32_t *dst = &v->fb[sy * SIDEARMS_FB_W];

        for (int sx = 0; sx < SIDEARMS_FB_W; sx++) {
            int bx = flip ? (511 - (64 + sx)) : (64 + sx);
            int mx = (bx + scrollx) & 0x0FFF;
            int col = mx >> 5;
            uint32_t off = bg_tile_offset(col, row);
            uint8_t t0 = v->bgtiles2[off];
            uint8_t t1 = v->bgtiles2[off + 1u];
            uint32_t code = (uint32_t)t0 | (((uint32_t)t1 & 1u) << 8);
            uint32_t color = ((uint32_t)t1 >> 3) & 0x1Fu;
            int flipx = (t1 & 0x02u) ? 1 : 0;
            int flipy = (t1 & 0x04u) ? 1 : 0;
            int py = flipy ? (31 - py_base) : py_base;
            int px = flipx ? (31 - (mx & 31)) : (mx & 31);
            uint8_t pen = v->tiles[code][py][px];
            if (pen != 15u) {
                dst[sx] = v->palette[(color << 4) | pen];
            }
        }
    }
}

static void draw_sprites_region(SidearmsVideo *v, const SidearmsHW *hw, int start_off, int end_off) {
    const uint8_t *spr = hw->spr_buf;
    int flip = hw->flipon ? 1 : 0;

    for (int offs = end_off - 32; offs >= start_off; offs -= 32) {
        int y = (int)spr[offs + 2];
        if (!y || spr[offs + 5] == 0xC3u) {
            continue;
        }
        uint32_t attr  = spr[offs + 1];
        uint32_t color = attr & 0x0Fu;
        uint32_t code  = (uint32_t)spr[offs] + ((attr << 3) & 0x700u);
        int x = (int)spr[offs + 3] + (int)((attr << 4) & 0x100u);

        if (flip) {
            x = (62 * 8) - x;
            y = (30 * 8) - y;
        }

        uint32_t pal_base = 512u + (color << 4);
        for (int py = 0; py < 16; py++) {
            int by = y + py;
            if (by < 16 || by > 239) continue;
            int sy = flip ? (15 - py) : py;
            uint32_t *dst_row = &v->fb[(by - 16) * SIDEARMS_FB_W];

            for (int px = 0; px < 16; px++) {
                int bx = x + px;
                if (bx < 64 || bx > 447) continue;
                int sx = flip ? (15 - px) : px;
                uint8_t pen = v->sprites[code][sy][sx];
                if (pen != 15u) {
                    dst_row[bx - 64] = v->palette[pal_base | pen];
                }
            }
        }
    }
}

static void draw_fg_layer(SidearmsVideo *v, const Z80CPU *cpu, const SidearmsHW *hw) {
    const uint8_t *vram = &cpu->mem[0xD000];
    const uint8_t *cram = &cpu->mem[0xD800];
    int flip = hw->flipon ? 1 : 0;

    for (int sy = 0; sy < SIDEARMS_FB_H; sy++) {
        int by = flip ? (255 - (16 + sy)) : (16 + sy);
        int row = (by >> 3) & 63;
        int py = by & 7;
        uint32_t *dst = &v->fb[sy * SIDEARMS_FB_W];

        for (int sx = 0; sx < SIDEARMS_FB_W; sx++) {
            int bx = flip ? (511 - (64 + sx)) : (64 + sx);
            int col = (bx >> 3) & 63;
            int idx = row * 64 + col;
            uint8_t attr = cram[idx];
            uint32_t code = (uint32_t)vram[idx] + (((uint32_t)attr << 2) & 0x300u);
            uint32_t color = attr & 0x3Fu;
            uint8_t pen = v->chars[code][py][bx & 7];
            if (pen != 3u) {
                dst[sx] = v->palette[768u + (color << 2) + pen];
            }
        }
    }
}

void sidearms_video_render_frame(SidearmsVideo *v, const Z80CPU *cpu, const SidearmsHW *hw) {
    update_palette(v, cpu);
    draw_starfield(v, hw);
    if (hw->bgon) {
        draw_bg_layer(v, hw);
    }
    if (hw->objon) {
        /* MAME sidearms.cpp:504-507 Side Arms sprite priority bands */
        draw_sprites_region(v, hw, 0x0700, 0x0800);
        draw_sprites_region(v, hw, 0x0E00, 0x1000);
        draw_sprites_region(v, hw, 0x0800, 0x0F00);
        draw_sprites_region(v, hw, 0x0000, 0x0700);
    }
    if (hw->charon) {
        draw_fg_layer(v, cpu, hw);
    }
}

int sidearms_video_save_ppm(const SidearmsVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", SIDEARMS_FB_W, SIDEARMS_FB_H);
    uint8_t row[SIDEARMS_FB_W * 3];
    for (int y = 0; y < SIDEARMS_FB_H; y++) {
        for (int x = 0; x < SIDEARMS_FB_W; x++) {
            uint32_t px = v->fb[y * SIDEARMS_FB_W + x];
            row[x * 3 + 0] = (uint8_t)((px >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((px >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(px & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

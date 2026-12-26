#include "video.h"
#include "hw.h"

#include <stdio.h>
#include <string.h>

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open GFX/PROM ROM: %s\n", path);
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

static uint8_t prom_nibble_to_u8(uint8_t val) {
    /* MAME system1_v.cpp:118-132 */
    return (uint8_t)(0x0Eu * ((val >> 0) & 1u)
                   + 0x1Fu * ((val >> 1) & 1u)
                   + 0x43u * ((val >> 2) & 1u)
                   + 0x8Fu * ((val >> 3) & 1u));
}

static void build_prom_palette(ChplftbVideo *v, const uint8_t *r_prom,
                               const uint8_t *g_prom, const uint8_t *b_prom) {
    for (int i = 0; i < 256; i++) {
        uint32_t r = prom_nibble_to_u8(r_prom[i]);
        uint32_t g = prom_nibble_to_u8(g_prom[i]);
        uint32_t b = prom_nibble_to_u8(b_prom[i]);
        v->indirect_rgb[i] = (r << 16) | (g << 8) | b;
    }
}

static void decode_tiles(ChplftbVideo *v, const uint8_t *tiles) {
    /* MAME system1.cpp:2181-2190 charlayout (4,096 tiles = 3 planes x 32 KB):
     *   plane 0 (0x00000..0x07FFF) = bit 2 (MSB)
     *   plane 1 (0x08000..0x0FFFF) = bit 1
     *   plane 2 (0x10000..0x17FFF) = bit 0 (LSB)
     */
    for (int code = 0; code < 4096; code++) {
        for (int ty = 0; ty < 8; ty++) {
            uint32_t off = (uint32_t)code * 8u + (uint32_t)ty;
            uint8_t p0 = tiles[0x00000u + off];
            uint8_t p1 = tiles[0x08000u + off];
            uint8_t p2 = tiles[0x10000u + off];
            uint8_t *dst = &v->tile_pix[code][ty * 8];
            for (int tx = 0; tx < 8; tx++) {
                int sh = 7 - tx;
                uint8_t b2 = (p0 >> sh) & 1u;
                uint8_t b1 = (p1 >> sh) & 1u;
                uint8_t b0 = (p2 >> sh) & 1u;
                dst[tx] = (uint8_t)((b2 << 2) | (b1 << 1) | b0);
            }
        }
    }
}

int chplftb_video_load_roms(ChplftbVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));

    static const struct {
        const char *name;
        size_t      off;
        size_t      size;
    } tile_roms[3] = {
        { "epr-7127.4", 0x00000u, 0x8000u },
        { "epr-7128.5", 0x08000u, 0x8000u },
        { "epr-7129.6", 0x10000u, 0x8000u },
    };

    static const struct {
        const char *name;
        size_t      off;
        size_t      size;
    } sprite_roms[4] = {
        { "epr-7121.87", 0x00000u, 0x8000u },
        { "epr-7120.86", 0x08000u, 0x8000u },
        { "epr-7123.89", 0x10000u, 0x8000u },
        { "epr-7122.88", 0x18000u, 0x8000u },
    };

    uint8_t tiles[0x18000];
    for (int i = 0; i < 3; i++) {
        if (!load_exact(rom_dir, tile_roms[i].name, &tiles[tile_roms[i].off], tile_roms[i].size)) {
            return 0;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (!load_exact(rom_dir, sprite_roms[i].name, &v->sprites[sprite_roms[i].off], sprite_roms[i].size)) {
            return 0;
        }
    }

    uint8_t r_prom[256], g_prom[256], b_prom[256];
    if (!load_exact(rom_dir, "pr7119.20", r_prom, sizeof(r_prom))) return 0;
    if (!load_exact(rom_dir, "pr7118.14", g_prom, sizeof(g_prom))) return 0;
    if (!load_exact(rom_dir, "pr7117.8",  b_prom, sizeof(b_prom))) return 0;
    if (!load_exact(rom_dir, "pr5317.28", v->lookup_prom, sizeof(v->lookup_prom))) return 0;

    decode_tiles(v, tiles);
    build_prom_palette(v, r_prom, g_prom, b_prom);
    return 1;
}

static void draw_sprites_lines(ChplftbVideo *v, const uint8_t *spriteram, ChplftbHW *hw,
                               int y_start, int y_end, int flipscreen, int sprxoffset) {
    memset(&v->spr_line_buf[y_start][0], 0,
           (size_t)(y_end - y_start) * CHPLFTB_INT_W * sizeof(uint16_t));

    /* Up to 32 sprites total (MAME system1_v.cpp:388-467); Choplifter has 4 sprite banks */
    for (int spritenum = 0; spritenum < 32; spritenum++) {
        const uint8_t *sd = &spriteram[spritenum * 16];
        if (sd[0] == 0xFFu) {
            return;
        }

        uint16_t srcaddr = (uint16_t)(sd[6] | ((uint16_t)sd[7] << 8));
        uint16_t stride  = (uint16_t)(sd[4] | ((uint16_t)sd[5] << 8));
        uint8_t bank = (uint8_t)((((sd[3] & 0x80u) >> 7)
                                | ((sd[3] & 0x40u) >> 5)
                                | ((sd[3] & 0x20u) >> 3)) & 3u);
        const uint8_t *gfxbank = &v->sprites[(size_t)bank * 0x8000u];
        int xstart = (int)((sd[2] | ((uint16_t)sd[3] << 8)) & 0x1FFu) + sprxoffset;
        int top    = (int)sd[0] + 1;
        int bottom = (int)sd[1] + 1;
        uint16_t palettebase = (uint16_t)(spritenum << 4);

        if (flipscreen) {
            int tmp = top;
            top = 256 - bottom;
            bottom = 256 - tmp;
        }

        for (int y = top; y < bottom; y++) {
            /* Always advance srcaddr by row stride BEFORE clipping check */
            srcaddr = (uint16_t)(srcaddr + stride);

            if (y < y_start || y >= y_end) {
                continue;
            }

            uint16_t *destbase = &v->spr_line_buf[y][0];
            int addrdelta = (srcaddr & 0x8000u) ? -1 : 1;

            for (int x = xstart, curaddr = (int)srcaddr, guard = 0;
                 guard < 256;
                 x += 4, curaddr += addrdelta, guard++) {
                uint8_t data = gfxbank[curaddr & 0x7FFFu];
                uint8_t color1, color2;

                if (!(curaddr & 0x8000)) {
                    color1 = (uint8_t)(data >> 4);
                    color2 = (uint8_t)(data & 0x0Fu);
                } else {
                    color1 = (uint8_t)(data & 0x0Fu);
                    color2 = (uint8_t)(data >> 4);
                }

                if (color1 == 0x0Fu) {
                    break;
                }
                if (color1 != 0u) {
                    for (int i = 0; i < 2; i++) {
                        int effx = flipscreen ? (0x1FE - (x + i)) : (x + i);
                        if ((unsigned)effx < CHPLFTB_INT_W) {
                            uint16_t prevpix = destbase[effx];
                            if ((prevpix & 0x0Fu) != 0u) {
                                hw->sprite_collide[((prevpix >> 4) & 0x1Fu) + (uint32_t)spritenum * 32u] = 1u;
                                hw->sprite_collide_summary = 1u;
                            }
                            destbase[effx] = (uint16_t)(color1 | palettebase);
                        }
                    }
                }

                if (color2 == 0x0Fu) {
                    break;
                }
                if (color2 != 0u) {
                    for (int i = 0; i < 2; i++) {
                        int effx = flipscreen ? (0x1FE - (x + 2 + i)) : (x + 2 + i);
                        if ((unsigned)effx < CHPLFTB_INT_W) {
                            uint16_t prevpix = destbase[effx];
                            if ((prevpix & 0x0Fu) != 0u) {
                                hw->sprite_collide[((prevpix >> 4) & 0x1Fu) + (uint32_t)spritenum * 32u] = 1u;
                                hw->sprite_collide_summary = 1u;
                            }
                            destbase[effx] = (uint16_t)(color2 | palettebase);
                        }
                    }
                }
            }
        }
    }
}

static void sample_tilemap_row(const ChplftbVideo *v, const uint8_t *page_ram,
                               int py, int flipscreen, uint16_t out_row[256]) {
    int fy = flipscreen ? (255 - (py & 0xFF)) : (py & 0xFF);
    int trow_base = (fy >> 3) << 5;
    int ty_off = (fy & 7) << 3;

    for (int col = 0; col < 32; col++) {
        int mcol = flipscreen ? (31 - col) : col;
        int tile_idx = trow_base | mcol;
        uint16_t td = (uint16_t)(page_ram[tile_idx * 2] | ((uint16_t)page_ram[tile_idx * 2 + 1] << 8));
        uint32_t code = (((uint32_t)td >> 4) & 0x800u) | (uint32_t)(td & 0x7FFu);
        uint16_t color_shift = (uint16_t)(((td >> 5) & 0xFFu) << 3);
        const uint8_t *pixrow = &v->tile_pix[code & 0xFFFu][ty_off];
        uint16_t *dst = &out_row[col * 8];

        if (!flipscreen) {
            for (int tx = 0; tx < 8; tx++) {
                dst[tx] = (uint16_t)(color_shift | pixrow[tx]);
            }
        } else {
            for (int tx = 0; tx < 8; tx++) {
                dst[tx] = (uint16_t)(color_shift | pixrow[7 - tx]);
            }
        }
    }
}

void chplftb_video_render_lines(ChplftbVideo *v, const Z80CPU *cpu, ChplftbHW *hw,
                                int y_start, int y_end) {
    if (y_start < 0) y_start = 0;
    if (y_end > CHPLFTB_INT_H) y_end = CHPLFTB_INT_H;
    if (y_start >= y_end) {
        return;
    }

    /* Bit 4 of video_mode blanks the screen (MAME system1_v.cpp:477-481) */
    if (hw->video_mode & 0x10u) {
        memset(&v->fb[y_start * CHPLFTB_FB_W], 0,
               (size_t)(y_end - y_start) * CHPLFTB_FB_W * sizeof(uint32_t));
        return;
    }

    const int flipscreen = (hw->video_mode & 0x80u) != 0u;
    const int sprxoffset = flipscreen ? -14 : 14;
    const uint8_t *spriteram  = &cpu->mem[0xD000u];
    const uint8_t *paletteram = &cpu->mem[0xD800u];
    const uint8_t *vram       = hw->vram;
    const uint8_t *fg_ram     = &vram[0x0000u]; /* Foreground fixed to page 0 */

    /* 4 independent background pages (MAME screen_update_system2_rowscroll) */
    const uint8_t bg_page[4] = {
        (uint8_t)(vram[0x740u] & 7u),
        (uint8_t)(vram[0x742u] & 7u),
        (uint8_t)(vram[0x744u] & 7u),
        (uint8_t)(vram[0x746u] & 7u),
    };

    int rowscroll[32];
    int yscroll;
    if (!flipscreen) {
        for (int r = 0; r < 32; r++) {
            int raw = (int)((vram[0x7C0 + r * 2] | ((uint16_t)vram[0x7C1 + r * 2] << 8)) & 0x1FFu);
            rowscroll[r] = raw - 512 + 10;
        }
        yscroll = (int)vram[0x7BAu];
    } else {
        for (int r = 0; r < 32; r++) {
            int raw = (int)((vram[0x7FE - r * 2] | ((uint16_t)vram[0x7FF - r * 2] << 8)) & 0x1FFu);
            rowscroll[r] = 512 + 512 + 10 - (raw - 512 + 10);
        }
        yscroll = 512 + 512 - (int)vram[0x784u];
    }

    /* Step A: Render sprites + sprite-to-sprite hardware collisions */
    draw_sprites_lines(v, spriteram, hw, y_start, y_end, flipscreen, sprxoffset);

    /* Step B: Tilemap mix + priority PROM + mixer collision + 12-bit PROM palette */
    uint16_t fg_row[256];
    uint16_t bg_row_l[256];
    uint16_t bg_row_r[256];
    const uint8_t *prom = v->lookup_prom;
    const uint32_t *ind = v->indirect_rgb;

    for (int y = y_start; y < y_end; y++) {
        sample_tilemap_row(v, fg_ram, y & 0xFF, flipscreen, fg_row);

        int bgy = (y + yscroll) & 0x1FF;
        int p_row = (bgy >> 8) * 2;
        sample_tilemap_row(v, &vram[(size_t)bg_page[p_row + 0] * 0x800u], bgy & 0xFF, flipscreen, bg_row_l);
        sample_tilemap_row(v, &vram[(size_t)bg_page[p_row + 1] * 0x800u], bgy & 0xFF, flipscreen, bg_row_r);

        int bgxscroll = rowscroll[(y >> 3) & 0x1F];
        const uint16_t *sprbase = &v->spr_line_buf[y][0];
        uint32_t *fb_row = &v->fb[y * CHPLFTB_FB_W];

        for (int x = 0; x < CHPLFTB_INT_W; x++) {
            int bgx = ((x - bgxscroll) >> 1) & 0x1FF;
            uint16_t fgpix  = fg_row[(x >> 1) & 0xFF];
            uint16_t bgpix  = (bgx & 0x100) ? bg_row_r[bgx & 0xFF] : bg_row_l[bgx & 0xFF];
            uint16_t sprpix = sprbase[x];

            uint8_t lookup_idx = (uint8_t)((((sprpix & 0x0Fu) == 0u) << 0)
                                         | (((fgpix & 7u) == 0u) << 1)
                                         | (((fgpix >> 9) & 3u) << 2)
                                         | (((bgpix & 7u) == 0u) << 4)
                                         | (((bgpix >> 9) & 3u) << 5));
            uint8_t lv = prom[lookup_idx];

            /* Mixer collision (sprite vs BG/FG via PROM bits 2 & 3) */
            if ((lv & 4u) == 0u) {
                hw->mix_collide[((lv & 8u) << 2) | ((sprpix >> 4) & 0x1Fu)] = 1u;
                hw->mix_collide_summary = 1u;
            }

            if ((x & 1) == 0) {
                uint8_t sel = lv & 3u;
                uint16_t pal_idx;
                if (sel == 0u) {
                    pal_idx = (uint16_t)(0x000u | (sprpix & 0x1FFu));
                } else if (sel == 1u) {
                    pal_idx = (uint16_t)(0x200u | (fgpix & 0x1FFu));
                } else {
                    pal_idx = (uint16_t)(0x400u | (bgpix & 0x1FFu));
                }
                fb_row[x >> 1] = ind[paletteram[pal_idx & 0x7FFu]];
            }
        }
    }
}

int chplftb_video_save_ppm(const ChplftbVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }

    fprintf(fp, "P6\n%d %d\n255\n", CHPLFTB_FB_W, CHPLFTB_FB_H);
    uint8_t row_rgb[CHPLFTB_FB_W * 3];
    for (int y = 0; y < CHPLFTB_FB_H; y++) {
        const uint32_t *src = &v->fb[y * CHPLFTB_FB_W];
        for (int x = 0; x < CHPLFTB_FB_W; x++) {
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

#include "video.h"
#include "hw.h"

#include <math.h>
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

static uint8_t clamp_u8(double val) {
    int n = (int)(val + 0.5);
    if (n < 0) n = 0;
    if (n > 255) n = 255;
    return (uint8_t)n;
}

static void build_resistor_palette(MyheroVideo *v) {
    /* MAME system1_v.cpp:122-160 — BBGGGRRR resistor network:
     *   R/G: 995, 495, 250 ohms (bits 0..2 / 3..5)
     *   B:   495, 250 ohms      (bits 6..7)
     */
    const double rg_g0 = 1.0 / 995.0;
    const double rg_g1 = 1.0 / 495.0;
    const double rg_g2 = 1.0 / 250.0;
    const double rg_scale = 255.0 / (rg_g0 + rg_g1 + rg_g2);

    const double b_g0 = 1.0 / 495.0;
    const double b_g1 = 1.0 / 250.0;
    const double b_scale = 255.0 / (b_g0 + b_g1);

    for (int i = 0; i < 256; i++) {
        double r_sum = ((i & 0x01) ? rg_g0 : 0.0)
                     + ((i & 0x02) ? rg_g1 : 0.0)
                     + ((i & 0x04) ? rg_g2 : 0.0);
        double g_sum = ((i & 0x08) ? rg_g0 : 0.0)
                     + ((i & 0x10) ? rg_g1 : 0.0)
                     + ((i & 0x20) ? rg_g2 : 0.0);
        double b_sum = ((i & 0x40) ? b_g0 : 0.0)
                     + ((i & 0x80) ? b_g1 : 0.0);

        uint32_t r = clamp_u8(r_sum * rg_scale);
        uint32_t g = clamp_u8(g_sum * rg_scale);
        uint32_t b = clamp_u8(b_sum * b_scale);
        v->indirect_rgb[i] = (r << 16) | (g << 8) | b;
    }
}

static void decode_tiles(MyheroVideo *v, const uint8_t *tiles) {
    /* MAME system1.cpp:2181-2190 charlayout:
     *   plane 0 (0x0000..0x3FFF) = bit 2 (MSB)
     *   plane 1 (0x4000..0x7FFF) = bit 1
     *   plane 2 (0x8000..0xBFFF) = bit 0 (LSB)
     */
    for (int code = 0; code < 2048; code++) {
        for (int ty = 0; ty < 8; ty++) {
            uint32_t off = (uint32_t)code * 8u + (uint32_t)ty;
            uint8_t p0 = tiles[0x0000u + off];
            uint8_t p1 = tiles[0x4000u + off];
            uint8_t p2 = tiles[0x8000u + off];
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

int myhero_video_load_roms(MyheroVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));

    static const struct {
        const char *name;
        size_t      off;
        size_t      size;
    } tile_roms[6] = {
        { "epr-6966.62", 0x0000u, 0x2000u },
        { "epr-6961.61", 0x2000u, 0x2000u },
        { "epr-6960.64", 0x4000u, 0x2000u },
        { "epr-6959.63", 0x6000u, 0x2000u },
        { "epr-6958.66", 0x8000u, 0x2000u },
        { "epr-6957.65", 0xA000u, 0x2000u },
    };

    static const struct {
        const char *name;
        size_t      off;
        size_t      size;
    } sprite_roms[4] = {
        { "epr-6921.117", 0x0000u, 0x4000u },
        { "epr-6923.04",  0x4000u, 0x4000u },
        { "epr-6922.110", 0x8000u, 0x4000u },
        { "epr-6924.05",  0xC000u, 0x4000u },
    };

    uint8_t tiles[0xC000];
    for (int i = 0; i < 6; i++) {
        if (!load_exact(rom_dir, tile_roms[i].name, &tiles[tile_roms[i].off], tile_roms[i].size)) {
            return 0;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (!load_exact(rom_dir, sprite_roms[i].name, &v->sprites[sprite_roms[i].off], sprite_roms[i].size)) {
            return 0;
        }
    }
    if (!load_exact(rom_dir, "pr-5317.76", v->lookup_prom, sizeof(v->lookup_prom))) {
        return 0;
    }

    decode_tiles(v, tiles);
    build_resistor_palette(v);
    return 1;
}

static void draw_sprites_lines(MyheroVideo *v, const uint8_t *spriteram, MyheroHW *hw,
                               int y_start, int y_end, int flipscreen) {
    /* Clear sprite line buffer for the requested scanline slice */
    memset(&v->spr_line_buf[y_start][0], 0,
           (size_t)(y_end - y_start) * MYHERO_INT_W * sizeof(uint16_t));

    /* Up to 32 sprites total (MAME system1_v.cpp:365-467) */
    for (int spritenum = 0; spritenum < 32; spritenum++) {
        const uint8_t *sd = &spriteram[spritenum * 16];
        /* First byte 0xFF terminates the entire sprite list */
        if (sd[0] == 0xFFu) {
            return;
        }

        uint16_t srcaddr = (uint16_t)(sd[6] | ((uint16_t)sd[7] << 8));
        uint16_t stride  = (uint16_t)(sd[4] | ((uint16_t)sd[5] << 8));
        uint8_t  bank    = (uint8_t)((((sd[3] & 0x80u) >> 7)
                                    | ((sd[3] & 0x40u) >> 5)
                                    | ((sd[3] & 0x20u) >> 3)) & 1u);
        int xstart = (int)((sd[2] | ((uint16_t)sd[3] << 8)) & 0x1FFu);
        int top    = (int)sd[0] + 1;
        int bottom = (int)sd[1] + 1;
        uint16_t palettebase = (uint16_t)(spritenum << 4);
        const uint8_t *gfxbank = &v->sprites[(size_t)bank * 0x8000u];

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
                        if ((unsigned)effx < MYHERO_INT_W) {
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
                        if ((unsigned)effx < MYHERO_INT_W) {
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

static void sample_tilemap_row(const MyheroVideo *v, const uint8_t *page_ram,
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
        const uint8_t *pixrow = &v->tile_pix[code & 0x7FFu][ty_off];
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

void myhero_video_render_lines(MyheroVideo *v, const Z80CPU *cpu, MyheroHW *hw,
                             int y_start, int y_end) {
    if (y_start < 0) y_start = 0;
    if (y_end > MYHERO_INT_H) y_end = MYHERO_INT_H;
    if (y_start >= y_end) {
        return;
    }

    /* Bit 4 of video_mode blanks the screen (MAME system1_v.cpp:477-481) */
    if (hw->video_mode & 0x10u) {
        memset(&v->fb[y_start * MYHERO_FB_W], 0,
               (size_t)(y_end - y_start) * MYHERO_FB_W * sizeof(uint32_t));
        return;
    }

    const int flipscreen = (hw->video_mode & 0x80u) != 0u;
    const uint8_t *spriteram  = &cpu->mem[0xD000u];
    const uint8_t *paletteram = &cpu->mem[0xD800u];
    const uint8_t *videoram   = &cpu->mem[0xE000u];
    const uint8_t *bg_ram     = &videoram[0x0000u]; /* Page 0: scrolling BG */
    const uint8_t *fg_ram     = &videoram[0x0800u]; /* Page 1: fixed FG */

    /* Step A: Render sprites + sprite-to-sprite hardware collisions */
    draw_sprites_lines(v, spriteram, hw, y_start, y_end, flipscreen);

    /* System 1 fixed scroll offsets (MAME system1_v.cpp:526-535) */
    int xscroll = (int)(int16_t)((uint16_t)(videoram[0xFFCu] | ((uint16_t)videoram[0xFFDu] << 8)) + 28u);
    int yscroll = (int)videoram[0xFBDu];
    if (flipscreen) {
        xscroll = 640 - (xscroll & 0x1FF);
        yscroll = 764 - (yscroll & 0x1FF);
    }

    /* Step B: Tilemap mix + priority PROM + mixer collision + resistor palette */
    uint16_t fg_row[256];
    uint16_t bg_row[256];
    const uint8_t *prom = v->lookup_prom;
    const uint32_t *ind = v->indirect_rgb;

    for (int y = y_start; y < y_end; y++) {
        sample_tilemap_row(v, fg_ram, y & 0xFF, flipscreen, fg_row);
        sample_tilemap_row(v, bg_ram, (y + yscroll) & 0xFF, flipscreen, bg_row);

        const uint16_t *sprbase = &v->spr_line_buf[y][0];
        uint32_t *fb_row = &v->fb[y * MYHERO_FB_W];

        for (int x = 0; x < MYHERO_INT_W; x++) {
            int bgx = ((x - xscroll) >> 1) & 0xFF;
            uint16_t fgpix  = fg_row[(x >> 1) & 0xFF];
            uint16_t bgpix  = bg_row[bgx];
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

int myhero_video_save_ppm(const MyheroVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }

    fprintf(fp, "P6\n%d %d\n255\n", MYHERO_FB_W, MYHERO_FB_H);
    uint8_t row_rgb[MYHERO_FB_W * 3];
    for (int y = 0; y < MYHERO_FB_H; y++) {
        const uint32_t *src = &v->fb[y * MYHERO_FB_W];
        for (int x = 0; x < MYHERO_FB_W; x++) {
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

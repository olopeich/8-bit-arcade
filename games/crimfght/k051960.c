#include "k051960.h"

#include <stdio.h>
#include <string.h>

static int load_32word_half(const char *rom_dir, const char *name, uint8_t *dst, int off2) {
    uint8_t buf[0x80000];
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open K051960 ROM: %s\n", path);
        return 0;
    }
    size_t got = fread(buf, 1, sizeof(buf), fp);
    fclose(fp);
    if (got != sizeof(buf)) {
        fprintf(stderr, "[ERROR] Unexpected size in %s: %zu != %zu\n", path, got, sizeof(buf));
        return 0;
    }
    for (size_t i = 0; i < sizeof(buf); i += 2u) {
        dst[i * 2u + (size_t)off2 + 0u] = buf[i + 0u];
        dst[i * 2u + (size_t)off2 + 1u] = buf[i + 1u];
    }
    return 1;
}

static void decode_sprites(K051960 *s) {
    /* MAME spritelayout: 16x16 4-bpp, plane offsets { 0, 8, 16, 24 }, 128 bytes/sprite
     * Four 8x8 quadrants: TL(+0), TR(+32), BL(+64), BR(+96)
     */
    for (uint32_t c = 0; c < 8192u; c++) {
        const uint8_t *base = &s->raw_rom[c * 128u];
        uint8_t *dst        = s->sprites[c];
        for (uint32_t qy = 0; qy < 2u; qy++) {
            for (uint32_t qx = 0; qx < 2u; qx++) {
                const uint8_t *qsrc = &base[(qy * 64u) + (qx * 32u)];
                for (uint32_t y = 0; y < 8u; y++) {
                    uint8_t b3 = qsrc[y * 4u + 0u]; /* MSB plane (offset 0) */
                    uint8_t b2 = qsrc[y * 4u + 1u]; /* plane offset 8 */
                    uint8_t b1 = qsrc[y * 4u + 2u]; /* plane offset 16 */
                    uint8_t b0 = qsrc[y * 4u + 3u]; /* LSB plane (offset 24) */
                    uint8_t *drow = &dst[(qy * 8u + y) * 16u + qx * 8u];
                    for (uint32_t x = 0; x < 8u; x++) {
                        int sh = 7 - (int)x;
                        drow[x] = (uint8_t)(
                            (((b3 >> sh) & 1u) << 3) |
                            (((b2 >> sh) & 1u) << 2) |
                            (((b1 >> sh) & 1u) << 1) |
                            (((b0 >> sh) & 1u) << 0)
                        );
                    }
                }
            }
        }
    }
}

int k051960_load_roms(K051960 *s, const char *rom_dir,
                      const char *rom_lo, const char *rom_hi) {
    memset(s, 0, sizeof(*s));
    if (!load_32word_half(rom_dir, rom_lo, s->raw_rom, 0)) return 0;
    if (!load_32word_half(rom_dir, rom_hi, s->raw_rom, 2)) return 0;
    decode_sprites(s);
    return 1;
}

void k051960_reset(K051960 *s) {
    memset(&s->st, 0, sizeof(s->st));
}

static uint8_t fetch_rom_data(const K051960 *s, uint8_t offset) {
    uint32_t addr = (uint32_t)s->st.romoffset
                  + ((uint32_t)s->st.spriterombank[0] << 8)
                  + ((uint32_t)(s->st.spriterombank[1] & 0x03u) << 16);
    uint32_t code = (addr & 0x3FFE0u) >> 5;
    uint32_t off1 = addr & 0x1Fu;
    /* crimfght sprite_callback does not alter code */
    uint32_t byte_addr = ((code << 7) | (off1 << 2) | (uint32_t)(offset & 3u)) & (sizeof(s->raw_rom) - 1u);
    return s->raw_rom[byte_addr];
}

uint8_t k051960_r(K051960 *s, uint16_t offset) {
    offset &= 0x3FFu;
    if (s->st.control & 0x20u) {
        s->st.romoffset = (uint8_t)((offset & 0x3FCu) >> 2);
        return fetch_rom_data(s, (uint8_t)(offset & 3u));
    }
    return s->st.ram[offset];
}

void k051960_w(K051960 *s, uint16_t offset, uint8_t data) {
    s->st.ram[offset & 0x3FFu] = data;
}

uint8_t k051937_r(K051960 *s, uint16_t offset, uint64_t cpu_cycles) {
    offset &= 7u;
    if ((s->st.control & 0x20u) && (offset & 4u)) {
        return fetch_rom_data(s, (uint8_t)(offset & 3u));
    }
    if (offset == 0u) {
        return (cpu_cycles < s->st.busy_until_cycle) ? 1u : 0u;
    }
    return 0u;
}

void k051937_w(K051960 *s, uint16_t offset, uint8_t data) {
    offset &= 7u;
    if (offset == 0u) {
        s->st.control = data;
    } else if (offset == 1u) {
        s->st.shadow_config = (uint8_t)(data & 0x07u);
    } else if (offset >= 2u && offset < 5u) {
        s->st.spriterombank[offset - 2u] = data;
    }
}

int k051960_on_vblank(K051960 *s, uint64_t cpu_cycles) {
    if (!(s->st.control & 0x10u)) {
        memcpy(s->st.buffer, s->st.ram, sizeof(s->st.buffer));
        int active = 0;
        for (int i = 0; i < 0x400; i += 8) {
            if (s->st.buffer[i] & 0x80u) active++;
        }
        /* Convert ticks at 24 MHz to 3 MHz main CPU cycles (/8) */
        int32_t ticks = active * 32 + (128 - active) * 18;
        s->st.busy_until_cycle = cpu_cycles + (uint64_t)((ticks * 4) / 8);
    }
    return (s->st.control & 0x01u) ? 1 : 0;
}

static inline uint32_t darken_shadow(uint32_t rgb) {
    uint32_t r = (((rgb >> 16) & 0xFFu) * 5u) >> 3;
    uint32_t g = (((rgb >>  8) & 0xFFu) * 5u) >> 3;
    uint32_t b = ((rgb & 0xFFu) * 5u) >> 3;
    return (r << 16) | (g << 8) | b;
}

void k051960_draw_sprites(const K051960 *s, const uint32_t *pal_rgb,
                          uint32_t *fb, uint8_t *prio_buf) {
    static const int k_xoff[8]   = { 0, 1, 4, 5, 16, 17, 20, 21 };
    static const int k_yoff[8]   = { 0, 2, 8, 10, 32, 34, 40, 42 };
    static const int k_width[8]  = { 1, 2, 1, 2, 4, 2, 4, 8 };
    static const int k_height[8] = { 1, 1, 2, 2, 2, 4, 4, 8 };
    static const uint8_t k_zoomy_tbl[0x40] = {
        0x00, 0x01, 0x03, 0x05, 0x07, 0x09, 0x0A, 0x0C,
        0x0E, 0x0F, 0x11, 0x12, 0x14, 0x15, 0x16, 0x18,
        0x19, 0x1A, 0x1C, 0x1D, 0x1E, 0x1F, 0x20, 0x21,
        0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29,
        0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2E, 0x2F, 0x30,
        0x31, 0x31, 0x32, 0x33, 0x34, 0x34, 0x35, 0x36,
        0x36, 0x37, 0x38, 0x38, 0x39, 0x39, 0x3A, 0x3B,
        0x3B, 0x3C, 0x3C, 0x3D, 0x3D, 0x3E, 0x3E, 0x3F
    };

    int sorted[128];
    for (int i = 0; i < 128; i++) sorted[i] = -1;

    /* Front-to-back sort for priority-buffer masking */
    for (int offs = 0; offs < 0x400; offs += 8) {
        if (s->st.buffer[offs] & 0x80u) {
            int pri = (int)(s->st.buffer[offs] & 0x7Fu) ^ 0x7F;
            sorted[pri] = offs;
        }
    }

    int flip_scr = (s->st.control & 0x08u) != 0u;

    for (int sp = 0; sp < 128; sp++) {
        int offs = sorted[sp];
        if (offs < 0) continue;

        const uint8_t *e = &s->st.buffer[offs];
        int code  = (int)e[2] + (((int)e[1] & 0x1F) << 8);
        int raw_c = (int)e[3];

        /* Exact crimfght sprite_callback priority masks (GFX_PMASK_1=0x02, _2=0x04, _4=0x10) */
        uint8_t pmask = 0x00u;
        switch (raw_c & 0x70) {
            case 0x10: pmask = 0x00u; break;              /* over ABF */
            case 0x00: pmask = 0x10u; break;              /* over AB, not F */
            case 0x40: pmask = 0x14u; break;              /* over A, not BF */
            case 0x20:
            case 0x60: pmask = 0x16u; break;              /* over -, not ABF */
            case 0x50: pmask = 0x04u; break;              /* over AF, not B */
            case 0x30:
            case 0x70: pmask = 0x06u; break;              /* over F, not AB */
        }
        int shadow = !(s->st.shadow_config & 0x04u) &&
                     ((s->st.shadow_config & 0x02u) || (raw_c & 0x80));
        uint32_t cbase = (uint32_t)(256 + (raw_c & 0x0F) * 16);

        int size = (e[1] & 0xE0u) >> 5;
        int w = k_width[size];
        int h = k_height[size];
        if (w >= 2) code &= ~0x01;
        if (h >= 2) code &= ~0x02;
        if (w >= 4) code &= ~0x04;
        if (h >= 4) code &= ~0x08;
        if (w >= 8) code &= ~0x10;
        if (h >= 8) code &= ~0x20;

        int ox = ((int)e[6] * 256 + (int)e[7]) & 0x1FF;
        int oy = 256 - (((int)e[4] * 256 + (int)e[5]) & 0x1FF);
        int flipx = (e[6] & 0x02u) != 0u;
        int flipy = (e[4] & 0x02u) != 0u;

        int zx = (e[6] & 0xFCu) >> 2;
        int zoomx = (0x10000 / 128) * (128 - zx);

        int zy = (e[4] & 0xFCu) >> 2;
        int zoomy = 128 - (int)k_zoomy_tbl[zy];
        for (int i = 0; i < 3; i++) {
            if (h <= (1 << i)) zoomy = (zoomy + 1) / 2;
        }
        zoomy *= (8 / h);
        zoomy = (0x10000 / 128) * zoomy;

        if (flip_scr) {
            ox = 512 - ((zoomx * w) >> 12) - ox;
            oy = 256 - ((zoomy * h) >> 12) - oy;
            flipx = !flipx;
            flipy = !flipy;
        }

        if (zoomx == 0x10000 && zoomy == 0x10000) {
            for (int ty = 0; ty < h; ty++) {
                int sy0 = oy + 16 * ty;
                for (int tx = 0; tx < w; tx++) {
                    int c = code + k_xoff[flipx ? (w - 1 - tx) : tx]
                                 + k_yoff[flipy ? (h - 1 - ty) : ty];
                    c &= 8191;
                    int sx0 = ((ox + 16 * tx) & 0x1FF) - 96;
                    const uint8_t *spr = s->sprites[c];
                    for (int y = 0; y < 16; y++) {
                        int dy = sy0 + y;
                        if (dy < 16 || dy >= 240) continue;
                        int row_y = dy - 16;
                        int sy_px = flipy ? (15 - y) : y;
                        uint32_t *fb_row   = &fb[row_y * 320];
                        uint8_t  *prio_row = &prio_buf[row_y * 320];
                        const uint8_t *sp_row = &spr[sy_px * 16];
                        for (int x = 0; x < 16; x++) {
                            int dx = sx0 + x;
                            if (dx < 0 || dx >= 320) continue;
                            uint8_t pen = sp_row[flipx ? (15 - x) : x];
                            if (pen == 0u) continue;
                            uint8_t pr = prio_row[dx];
                            if (pr & 0x80u) continue;
                            if ((pr & pmask) == 0u) {
                                if (shadow && pen == 0x0Fu) {
                                    fb_row[dx] = darken_shadow(fb_row[dx]);
                                } else {
                                    fb_row[dx] = pal_rgb[(cbase | pen) & 511u];
                                }
                            }
                            prio_row[dx] = (uint8_t)(pr | 0x80u);
                        }
                    }
                }
            }
        } else {
            for (int ty = 0; ty < h; ty++) {
                int sy0 = oy + ((zoomy * ty + (1 << 11)) >> 12);
                int zh  = (oy + ((zoomy * (ty + 1) + (1 << 11)) >> 12)) - sy0;
                if (zh <= 0) continue;
                for (int tx = 0; tx < w; tx++) {
                    int sx_raw = ox + ((zoomx * tx + (1 << 11)) >> 12);
                    int zw     = (ox + ((zoomx * (tx + 1) + (1 << 11)) >> 12)) - sx_raw;
                    if (zw <= 0) continue;
                    int sx0 = (sx_raw & 0x1FF) - 96;
                    int c = code + k_xoff[flipx ? (w - 1 - tx) : tx]
                                 + k_yoff[flipy ? (h - 1 - ty) : ty];
                    c &= 8191;
                    const uint8_t *spr = s->sprites[c];
                    for (int y = 0; y < zh; y++) {
                        int dy = sy0 + y;
                        if (dy < 16 || dy >= 240) continue;
                        int row_y = dy - 16;
                        int sy_px = (y * 16) / zh;
                        if (sy_px >= 16) sy_px = 15;
                        if (flipy) sy_px = 15 - sy_px;
                        uint32_t *fb_row   = &fb[row_y * 320];
                        uint8_t  *prio_row = &prio_buf[row_y * 320];
                        const uint8_t *sp_row = &spr[sy_px * 16];
                        for (int x = 0; x < zw; x++) {
                            int dx = sx0 + x;
                            if (dx < 0 || dx >= 320) continue;
                            int sx_px = (x * 16) / zw;
                            if (sx_px >= 16) sx_px = 15;
                            if (flipx) sx_px = 15 - sx_px;
                            uint8_t pen = sp_row[sx_px];
                            if (pen == 0u) continue;
                            uint8_t pr = prio_row[dx];
                            if (pr & 0x80u) continue;
                            if ((pr & pmask) == 0u) {
                                if (shadow && pen == 0x0Fu) {
                                    fb_row[dx] = darken_shadow(fb_row[dx]);
                                } else {
                                    fb_row[dx] = pal_rgb[(cbase | pen) & 511u];
                                }
                            }
                            prio_row[dx] = (uint8_t)(pr | 0x80u);
                        }
                    }
                }
            }
        }
    }
}

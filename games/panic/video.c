#include "video.h"

#include <stdio.h>
#include <string.h>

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

static void build_palette(PanicVideo *v) {
    /* MAME cosmic_v.cpp: panic_palette
     * Bit 0 = R, Bit 1 = G, Bit 2 = B.
     * Bit 3 pulls Blue to 0xAA when Bit 2 is 0.
     */
    for (int i = 0; i < 16; i++) {
        uint32_t r = (i & 0x01) ? 0xFFu : 0x00u;
        uint32_t g = (i & 0x02) ? 0xFFu : 0x00u;
        uint32_t b = ((i & 0x0C) == 0x08) ? 0xAAu : ((i & 0x04) ? 0xFFu : 0x00u);
        v->bg_palette[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }

    for (int i = 0; i < 32; i++) {
        uint8_t idx = (uint8_t)(v->prom[i] & 0x07u);
        v->sprite_palette[i] = v->bg_palette[idx];
    }
}

static void decode_sprites(PanicVideo *v) {
    /* cosmic_spritelayout16 & cosmic_spritelayout32 (cosmic.cpp:712-740):
     * 8 KB gfx1 split into 2 bitplanes of 4 KB each.
     * Plane 0 (0x0000..0x0FFF) = MSB (bit 1), Plane 1 (0x1000..0x1FFF) = LSB (bit 0).
     * Pixels within each byte are MSB-first: bit = 7 - (x & 7).
     */
    const uint8_t *p0 = &v->gfx1[0x0000];
    const uint8_t *p1 = &v->gfx1[0x1000];

    for (uint32_t code = 0; code < 128u; code++) {
        uint32_t base = code * 32u;
        for (uint32_t sy = 0; sy < 16u; sy++) {
            for (uint32_t sx = 0; sx < 16u; sx++) {
                uint32_t boff = base + ((sx >= 8u) ? 16u : 0u) + sy;
                uint32_t shift = 7u - (sx & 7u);
                uint8_t b0 = (uint8_t)((p0[boff] >> shift) & 1u);
                uint8_t b1 = (uint8_t)((p1[boff] >> shift) & 1u);
                v->sprites16[code][sy][sx] = (uint8_t)((b0 << 1) | b1);
            }
        }
    }

    for (uint32_t code = 0; code < 32u; code++) {
        uint32_t base = code * 128u;
        for (uint32_t sy = 0; sy < 32u; sy++) {
            for (uint32_t sx = 0; sx < 32u; sx++) {
                uint32_t boff = base + (sx >> 3) * 32u + sy;
                uint32_t shift = 7u - (sx & 7u);
                uint8_t b0 = (uint8_t)((p0[boff] >> shift) & 1u);
                uint8_t b1 = (uint8_t)((p1[boff] >> shift) & 1u);
                v->sprites32[code][sy][sx] = (uint8_t)((b0 << 1) | b1);
            }
        }
    }
}

int panic_video_load_roms(PanicVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    if (!load_exact(rom_dir, "spcpanic.11", &v->gfx1[0x0000], 0x0800u)) return 0;
    if (!load_exact(rom_dir, "spcpanic.12", &v->gfx1[0x0800], 0x0800u)) return 0;
    if (!load_exact(rom_dir, "spcpanic.10", &v->gfx1[0x1000], 0x0800u)) return 0;
    if (!load_exact(rom_dir, "spcpanic.9",  &v->gfx1[0x1800], 0x0800u)) return 0;
    if (!load_exact(rom_dir, "82s123.sp",   v->prom,          0x0020u)) return 0;
    if (!load_exact(rom_dir, "spcpanic.8",  v->user1,         0x0800u)) return 0;

    build_palette(v);
    decode_sprites(v);
    return 1;
}

void panic_video_reset(PanicVideo *v) {
    memset(v->native_fb, 0, sizeof(v->native_fb));
    memset(v->fb, 0, sizeof(v->fb));
}

static inline uint8_t panic_map_color(const PanicVideo *v, const uint8_t color_regs[3],
                                      uint8_t x, uint8_t y) {
    uint32_t offs = ((uint32_t)(color_regs[0] & 1u) << 9) |
                    ((uint32_t)(color_regs[2] & 1u) << 10) |
                    ((uint32_t)(x >> 4) << 5) |
                    (uint32_t)(y >> 3);
    uint8_t pen = v->user1[offs & 0x07FFu];
    if (color_regs[1]) {
        pen >>= 4;
    }
    return (uint8_t)(pen & 0x0Fu);
}

void panic_video_render(PanicVideo *v, const uint8_t *mem,
                        const uint8_t spriteram[32],
                        const uint8_t color_regs[3],
                        uint8_t flip_screen) {
    const uint8_t *vram = &mem[0x4000];
    const int flip = flip_screen ? 1 : 0;

    /* 1. Clear visible native framebuffer (256x192) to black */
    for (int i = 0; i < PANIC_NATIVE_W * PANIC_NATIVE_H; i++) {
        v->native_fb[i] = 0xFF000000u;
    }

    /* 2. Draw 1-bpp bitmap (0x4000..0x5FFF), colored per 16x8 cell via spcpanic.8 */
    for (uint32_t offs = 0; offs < 0x2000u; offs++) {
        uint8_t data = vram[offs];
        if (data == 0u) continue;

        uint8_t x0 = (uint8_t)((offs << 3) & 0xFFu);
        uint8_t y  = (uint8_t)(offs >> 5);
        uint8_t pen = panic_map_color(v, color_regs, x0, y);
        uint32_t argb = v->bg_palette[pen];

        int py = flip ? (255 - (int)y) : (int)y;
        if (py < 32 || py >= 224) continue;
        uint32_t *dst_row = &v->native_fb[(py - 32) * PANIC_NATIVE_W];

        for (int i = 0; i < 8; i++) {
            if (data & (0x80u >> i)) {
                int px = flip ? (255 - (int)(uint8_t)(x0 + (uint8_t)i))
                              : (int)(uint8_t)(x0 + (uint8_t)i);
                dst_row[px] = argb;
            }
        }
    }

    /* 3. Draw 8 sprites (offs = 28 down to 0 step -4), matching cosmic_v.cpp:209-238 */
    for (int offs = 28; offs >= 0; offs -= 4) {
        uint8_t s0 = spriteram[offs];
        if (s0 == 0u) continue;

        uint8_t s1 = spriteram[offs + 1];
        uint8_t s2 = spriteram[offs + 2];
        uint8_t s3 = spriteram[offs + 3];

        uint32_t code  = (uint32_t)((~s0) & 0x3Fu);
        uint32_t color = (uint32_t)((~s3) & 0x07u);
        code |= (uint32_t)(s3 & 0x08u) << 3;

        int flipy = ((~s0) & 0x40u) ? 1 : 0;
        int sx0   = 256 - (int)s2;
        int sy0   = (int)s1;
        const uint32_t *pal = &v->sprite_palette[color * 4u];

        if (s0 & 0x80u) {
            /* 16x16 sprite */
            const uint8_t (*spr)[16] = v->sprites16[code & 127u];
            for (int sy = 0; sy < 16; sy++) {
                int py = sy0 + sy;
                if (py < 32 || py >= 224) continue;
                int src_y = flipy ? (15 - sy) : sy;
                uint32_t *dst_row = &v->native_fb[(py - 32) * PANIC_NATIVE_W];
                for (int sx = 0; sx < 16; sx++) {
                    int px = sx0 + sx;
                    if (px < 0 || px >= 256) continue;
                    uint8_t pen = spr[src_y][sx];
                    if (pen != 0u) {
                        dst_row[px] = pal[pen];
                    }
                }
            }
        } else {
            /* 32x32 sprite */
            const uint8_t (*spr)[32] = v->sprites32[(code >> 2) & 31u];
            for (int sy = 0; sy < 32; sy++) {
                int py = sy0 + sy;
                if (py < 32 || py >= 224) continue;
                int src_y = flipy ? (31 - sy) : sy;
                uint32_t *dst_row = &v->native_fb[(py - 32) * PANIC_NATIVE_W];
                for (int sx = 0; sx < 32; sx++) {
                    int px = sx0 + sx;
                    if (px < 0 || px >= 256) continue;
                    uint8_t pen = spr[src_y][sx];
                    if (pen != 0u) {
                        dst_row[px] = pal[pen];
                    }
                }
            }
        }
    }

    /* 4. Rotate native 256x192 -> vertical ROT270 192x256 */
    for (int ny = 0; ny < PANIC_NATIVE_H; ny++) {
        const uint32_t *src_row = &v->native_fb[ny * PANIC_NATIVE_W];
        int out_x = ny;
        for (int nx = 0; nx < PANIC_NATIVE_W; nx++) {
            int out_y = 255 - nx;
            v->fb[out_y * PANIC_FB_W + out_x] = src_row[nx];
        }
    }
}

const uint32_t *panic_video_framebuffer(const PanicVideo *v) {
    return v->fb;
}

int panic_video_save_ppm(const PanicVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open PPM for write: %s\n", path);
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", PANIC_FB_W, PANIC_FB_H);
    uint8_t row[PANIC_FB_W * 3];
    for (int y = 0; y < PANIC_FB_H; y++) {
        const uint32_t *src = &v->fb[y * PANIC_FB_W];
        for (int x = 0; x < PANIC_FB_W; x++) {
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

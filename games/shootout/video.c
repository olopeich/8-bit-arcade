#include "video.h"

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

static void build_palette(ShootoutVideo *v, const uint8_t *prom) {
    /* MAME shootout.cpp:133-157: BBGGGRRR resistor weights */
    for (int i = 0; i < 256; i++) {
        uint8_t val = prom[i];
        int r = 0x21 * ((val >> 0) & 1) + 0x47 * ((val >> 1) & 1) + 0x97 * ((val >> 2) & 1);
        int g = 0x21 * ((val >> 3) & 1) + 0x47 * ((val >> 4) & 1) + 0x97 * ((val >> 5) & 1);
        int b = 0x52 * ((val >> 6) & 1) + 0xAD * ((val >> 7) & 1);
        v->palette_rgb[i] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
}

static void decode_chars(ShootoutVideo *v, const uint8_t *raw) {
    /* MAME shootout.cpp:486-494 char_layout:
     *   1024 8x8 2-bpp, plane offsets { 0, 4 } packed per byte
     *   x = 0..3 from 0x2000 + code*8 + y, x = 4..7 from code*8 + y
     */
    for (int code = 0; code < 1024; code++) {
        for (int y = 0; y < 8; y++) {
            uint8_t left  = raw[0x2000u + (size_t)code * 8u + (size_t)y];
            uint8_t right = raw[(size_t)code * 8u + (size_t)y];
            uint8_t *dst  = &v->chars[code][y * 8];
            for (int x = 0; x < 4; x++) {
                int sh = 3 - x;
                uint8_t b1 = (left >> (sh + 4)) & 1u;
                uint8_t b0 = (left >> sh) & 1u;
                dst[x] = (uint8_t)((b1 << 1) | b0);
            }
            for (int x = 0; x < 4; x++) {
                int sh = 3 - x;
                uint8_t b1 = (right >> (sh + 4)) & 1u;
                uint8_t b0 = (right >> sh) & 1u;
                dst[4 + x] = (uint8_t)((b1 << 1) | b0);
            }
        }
    }
}

static void decode_tiles(ShootoutVideo *v, const uint8_t *raw) {
    /* MAME shootout.cpp:506-514 tile_layout:
     *   2048 8x8 2-bpp, plane offsets { 0, 4 } packed per byte
     *   x = 0..3 from 0x4000 + code*8 + y, x = 4..7 from code*8 + y
     */
    for (int code = 0; code < 2048; code++) {
        for (int y = 0; y < 8; y++) {
            uint8_t left  = raw[0x4000u + (size_t)code * 8u + (size_t)y];
            uint8_t right = raw[(size_t)code * 8u + (size_t)y];
            uint8_t *dst  = &v->tiles[code][y * 8];
            for (int x = 0; x < 4; x++) {
                int sh = 3 - x;
                uint8_t b1 = (left >> (sh + 4)) & 1u;
                uint8_t b0 = (left >> sh) & 1u;
                dst[x] = (uint8_t)((b1 << 1) | b0);
            }
            for (int x = 0; x < 4; x++) {
                int sh = 3 - x;
                uint8_t b1 = (right >> (sh + 4)) & 1u;
                uint8_t b0 = (right >> sh) & 1u;
                dst[4 + x] = (uint8_t)((b1 << 1) | b0);
            }
        }
    }
}

static void decode_sprites(ShootoutVideo *v, const uint8_t *raw) {
    /* MAME shootout.cpp:495-505 sprite_layout:
     *   2048 16x16 3-bpp, planes at 0x00000 (MSB/bit2), 0x10000 (bit1), 0x20000 (LSB/bit0)
     *   x = 0..7 from code*32 + 16 + y, x = 8..15 from code*32 + y
     */
    for (int code = 0; code < 2048; code++) {
        size_t base = (size_t)code * 32u;
        for (int y = 0; y < 16; y++) {
            uint8_t p0_l = raw[0x00000u + base + 16u + (size_t)y];
            uint8_t p1_l = raw[0x10000u + base + 16u + (size_t)y];
            uint8_t p2_l = raw[0x20000u + base + 16u + (size_t)y];
            uint8_t p0_r = raw[0x00000u + base + (size_t)y];
            uint8_t p1_r = raw[0x10000u + base + (size_t)y];
            uint8_t p2_r = raw[0x20000u + base + (size_t)y];
            uint8_t *dst = &v->sprites[code][y * 16];
            for (int x = 0; x < 8; x++) {
                int sh = 7 - x;
                uint8_t b2 = (p0_l >> sh) & 1u;
                uint8_t b1 = (p1_l >> sh) & 1u;
                uint8_t b0 = (p2_l >> sh) & 1u;
                dst[x] = (uint8_t)((b2 << 2) | (b1 << 1) | b0);
            }
            for (int x = 0; x < 8; x++) {
                int sh = 7 - x;
                uint8_t b2 = (p0_r >> sh) & 1u;
                uint8_t b1 = (p1_r >> sh) & 1u;
                uint8_t b0 = (p2_r >> sh) & 1u;
                dst[8 + x] = (uint8_t)((b2 << 2) | (b1 << 1) | b0);
            }
        }
    }
}

int shootout_video_load_roms(ShootoutVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));

    static uint8_t chars_raw[0x4000];
    static uint8_t tiles_file[0x8000];
    static uint8_t tiles_raw[0x8000];
    static uint8_t sprites_raw[0x30000];
    static uint8_t prom_raw[0x0100];

    if (!load_exact(rom_dir, "cu11.h19", chars_raw, sizeof(chars_raw))) return 0;
    if (!load_exact(rom_dir, "cu10.h17", tiles_file, sizeof(tiles_file))) return 0;
    if (!load_exact(rom_dir, "cu04.c7",  &sprites_raw[0x00000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "cu03.c5",  &sprites_raw[0x08000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "cu06.c10", &sprites_raw[0x10000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "cu05.c9",  &sprites_raw[0x18000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "cu08.c13", &sprites_raw[0x20000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "cu07.c12", &sprites_raw[0x28000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "gb08.k10", prom_raw, sizeof(prom_raw))) return 0;

    /* MAME shootout.cpp:623-627 ROM_CONTINUE mapping for cu10.h17 */
    memcpy(&tiles_raw[0x0000], &tiles_file[0x0000], 0x2000);
    memcpy(&tiles_raw[0x4000], &tiles_file[0x2000], 0x2000);
    memcpy(&tiles_raw[0x2000], &tiles_file[0x4000], 0x2000);
    memcpy(&tiles_raw[0x6000], &tiles_file[0x6000], 0x2000);

    build_palette(v, prom_raw);
    decode_chars(v, chars_raw);
    decode_tiles(v, tiles_raw);
    decode_sprites(v, sprites_raw);
    return 1;
}

static void draw_sprite_16x16(ShootoutVideo *v, int code, int vx, int vy,
                              int flipx, int flipy, int behind_fg) {
    const uint8_t *src = v->sprites[code & 0x7FF];
    for (int sy = 0; sy < 16; sy++) {
        int dy = vy + sy;
        if ((unsigned)dy >= 256u) continue;
        int ty = flipy ? (15 - sy) : sy;
        const uint8_t *row = &src[ty * 16];
        for (int sx = 0; sx < 16; sx++) {
            int dx = vx + sx;
            if ((unsigned)dx >= 256u) continue;
            int tx = flipx ? (15 - sx) : sx;
            uint8_t pix = row[tx];
            if (pix == 0u) continue;
            if (behind_fg && v->prio[dy][dx] != 0u) continue;
            v->canvas[dy][dx] = (uint8_t)(64u + pix);
        }
    }
}

void shootout_video_render(ShootoutVideo *v, const M6502CPU *cpu, int flip_screen, uint64_t frame_num) {
    const uint8_t *tram = &cpu->mem[0x2000u];
    const uint8_t *vram = &cpu->mem[0x2800u];
    const uint8_t *sram = &cpu->mem[0x1800u];

    memset(v->prio, 0, sizeof(v->prio));

    /* Background tilemap (32x32, 8x8, 2-bpp, palette base 0) */
    for (int ty = 0; ty < 32; ty++) {
        for (int tx = 0; tx < 32; tx++) {
            int idx  = ty * 32 + tx;
            int attr = vram[idx + 0x400];
            int code = (vram[idx] | ((attr & 7) << 8)) & 0x7FF;
            uint8_t col_base = (uint8_t)((attr >> 4) * 4);
            const uint8_t *tile = v->tiles[code];
            int bx = tx * 8;
            int by = ty * 8;
            for (int py = 0; py < 8; py++) {
                int dy = flip_screen ? (255 - (by + py)) : (by + py);
                for (int px = 0; px < 8; px++) {
                    int dx = flip_screen ? (255 - (bx + px)) : (bx + px);
                    v->canvas[dy][dx] = (uint8_t)(col_base + tile[py * 8 + px]);
                }
            }
        }
    }

    /* Foreground text tilemap (32x32, 8x8, 2-bpp, palette base 128, pen 0 transparent) */
    for (int ty = 0; ty < 32; ty++) {
        for (int tx = 0; tx < 32; tx++) {
            int idx  = ty * 32 + tx;
            int attr = tram[idx + 0x400];
            int code = (tram[idx] | ((attr & 3) << 8)) & 0x3FF;
            uint8_t col_base = (uint8_t)(128u + (uint8_t)((attr >> 4) * 4));
            const uint8_t *chr = v->chars[code];
            int bx = tx * 8;
            int by = ty * 8;
            for (int py = 0; py < 8; py++) {
                int dy = flip_screen ? (255 - (by + py)) : (by + py);
                for (int px = 0; px < 8; px++) {
                    uint8_t pix = chr[py * 8 + px];
                    if (pix == 0u) continue;
                    int dx = flip_screen ? (255 - (bx + px)) : (bx + px);
                    v->canvas[dy][dx] = (uint8_t)(col_base + pix);
                    v->prio[dy][dx] = 1u;
                }
            }
        }
    }

    /* Sprites (128 entries, drawn 127 -> 0, m_sprites_bank_bits = 3 for US/World) */
    int b_flicker = (frame_num & 1u) != 0u;
    for (int count = 127; count >= 0; count--) {
        const uint8_t *src = &sram[count * 4];
        int attr = src[1];
        if (!(attr & 0x01)) continue;
        if (!b_flicker && (attr & 0x02)) continue;

        int behind_fg = (attr & 0x08) != 0;
        int sx = (240 - src[2]) & 0xFF;
        int sy = (240 - src[0]) & 0xFF;
        int number = src[3] | ((attr << 3) & 0x700);
        int flipx = (attr & 0x04) != 0;
        int flipy = 0;
        if (flip_screen) {
            flipx = !flipx;
            flipy = !flipy;
        }

        if (attr & 0x10) { /* double height (16x32) */
            number &= ~1;
            sy -= 16;
            int vx = flip_screen ? (240 - sx) : sx;
            int vy = flip_screen ? (240 - sy) : sy;
            draw_sprite_16x16(v, number, vx, vy, flipx, flipy, behind_fg);
            number++;
            sy += 16;
        }

        int vx = flip_screen ? (240 - sx) : sx;
        int vy = flip_screen ? (240 - sy) : sy;
        draw_sprite_16x16(v, number, vx, vy, flipx, flipy, behind_fg);
    }

    /* Output visible lines 8..247 with ROT180 */
    for (int ry = 0; ry < SHOOTOUT_FB_H; ry++) {
        const uint8_t *crow = v->canvas[8 + ry];
        uint32_t *dst = &v->fb[(SHOOTOUT_FB_H - 1 - ry) * SHOOTOUT_FB_W];
        for (int x = 0; x < SHOOTOUT_FB_W; x++) {
            dst[SHOOTOUT_FB_W - 1 - x] = v->palette_rgb[crow[x]];
        }
    }
}

int shootout_video_save_ppm(const ShootoutVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return 0;
    fprintf(fp, "P6\n%d %d\n255\n", SHOOTOUT_FB_W, SHOOTOUT_FB_H);
    for (int i = 0; i < SHOOTOUT_FB_W * SHOOTOUT_FB_H; i++) {
        uint32_t c = v->fb[i];
        uint8_t rgb[3] = {
            (uint8_t)((c >> 16) & 0xFFu),
            (uint8_t)((c >> 8) & 0xFFu),
            (uint8_t)(c & 0xFFu),
        };
        fwrite(rgb, 1, 3, fp);
    }
    fclose(fp);
    return 1;
}

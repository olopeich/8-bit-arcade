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

int pang_video_load_roms(PangVideo *v, const char *rom_dir) {
    memset(v->chars_rom, 0xFF, sizeof(v->chars_rom)); /* ROMREGION_ERASEFF */
    if (!load_exact(rom_dir, "pwe_02.1e", &v->chars_rom[0x000000], 0x20000)) return 0;
    if (!load_exact(rom_dir, "pw_03.2e",  &v->chars_rom[0x020000], 0x20000)) return 0;
    if (!load_exact(rom_dir, "pwe_04.1g", &v->chars_rom[0x080000], 0x20000)) return 0;
    if (!load_exact(rom_dir, "pw_05.2g",  &v->chars_rom[0x0A0000], 0x20000)) return 0;

    if (!load_exact(rom_dir, "pw_10.2k",  &v->sprites_rom[0x000000], 0x20000)) return 0;
    if (!load_exact(rom_dir, "pw_9.1k",   &v->sprites_rom[0x020000], 0x20000)) return 0;
    return 1;
}

static void update_palette(PangVideo *v, const uint8_t *palram) {
    for (int i = 0; i < 2048; i++) {
        uint16_t raw = (uint16_t)palram[i * 2] | ((uint16_t)palram[i * 2 + 1] << 8);
        uint32_t r = (uint32_t)((raw >> 8) & 0x0Fu) * 17u;
        uint32_t g = (uint32_t)((raw >> 4) & 0x0Fu) * 17u;
        uint32_t b = (uint32_t)(raw & 0x0Fu) * 17u;
        v->palette[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
}

static inline uint8_t decode_4bpp_pix(uint8_t b0, uint8_t b1, int k) {
    int s = 3 - k;
    uint8_t p3 = (uint8_t)((b0 >> (4 + s)) & 1u);
    uint8_t p2 = (uint8_t)((b0 >> s) & 1u);
    uint8_t p1 = (uint8_t)((b1 >> (4 + s)) & 1u);
    uint8_t p0 = (uint8_t)((b1 >> s) & 1u);
    return (uint8_t)((p0 << 3) | (p1 << 2) | (p2 << 1) | p3);
}

static void draw_tilemap(PangVideo *v, const PangHW *hw) {
    int flip = hw->flipscreen ? 1 : 0;

    for (int ty = 0; ty < 32; ty++) {
        for (int tx = 0; tx < 64; tx++) {
            int tile_idx = ty * 64 + tx;
            uint8_t attr = hw->colorram[tile_idx];
            uint32_t code = ((uint32_t)hw->videoram[tile_idx * 2] |
                             ((uint32_t)hw->videoram[tile_idx * 2 + 1] << 8)) & 0x7FFFu;
            uint32_t pal_base = (uint32_t)(attr & 0x7Fu) * 16u;
            int flipx = ((attr & 0x80u) != 0u) ^ flip;
            int flipy = flip;

            int sx = flip ? ((63 - tx) * 8) : (tx * 8);
            int sy = flip ? ((31 - ty) * 8) : (ty * 8);

            if (sx + 8 <= PANG_VIS_X0 || sx >= PANG_VIS_X0 + PANG_FB_W ||
                sy + 8 <= PANG_VIS_Y0 || sy >= PANG_VIS_Y0 + PANG_FB_H) {
                continue;
            }

            uint32_t tile_off = code * 16u;
            for (int y = 0; y < 8; y++) {
                int py = sy + y;
                if (py < PANG_VIS_Y0 || py >= PANG_VIS_Y0 + PANG_FB_H) continue;
                int src_y = flipy ? (7 - y) : y;
                uint32_t row_off = tile_off + (uint32_t)(src_y * 2);
                uint32_t *dst_row = &v->fb[(py - PANG_VIS_Y0) * PANG_FB_W];

                for (int x = 0; x < 8; x++) {
                    int px = sx + x;
                    if (px < PANG_VIS_X0 || px >= PANG_VIS_X0 + PANG_FB_W) continue;
                    int src_x = flipx ? (7 - x) : x;
                    uint32_t off = row_off + (uint32_t)(src_x >> 2);
                    uint8_t pen = decode_4bpp_pix(v->chars_rom[off],
                                                  v->chars_rom[0x80000u + off],
                                                  src_x & 3);
                    if (pen != 15u) {
                        dst_row[px - PANG_VIS_X0] = v->palette[pal_base + pen];
                    }
                }
            }
        }
    }
}

static void draw_sprites(PangVideo *v, const PangHW *hw) {
    int flip = hw->flipscreen ? 1 : 0;

    /* Skip last slot per MAME mitchell_state::draw_sprites */
    for (int offs = 0x1000 - 0x40; offs >= 0; offs -= 0x20) {
        uint32_t code = (uint32_t)hw->objram[offs];
        uint8_t  attr = hw->objram[offs + 1];
        uint32_t color = (uint32_t)(attr & 0x0Fu);
        int sx = (int)hw->objram[offs + 3] + ((int)(attr & 0x10u) << 4);
        int sy = (((int)hw->objram[offs + 2] + 8) & 0xFF) - 8;
        code = (code + ((uint32_t)(attr & 0xE0u) << 3)) & 0x7FFu;

        if (flip) {
            sx = 496 - sx;
            sy = 240 - sy;
        }

        if (sx + 16 <= PANG_VIS_X0 || sx >= PANG_VIS_X0 + PANG_FB_W ||
            sy + 16 <= PANG_VIS_Y0 || sy >= PANG_VIS_Y0 + PANG_FB_H) {
            continue;
        }

        uint32_t pal_base = color * 16u;
        uint32_t spr_off  = code * 64u;

        for (int y = 0; y < 16; y++) {
            int py = sy + y;
            if (py < PANG_VIS_Y0 || py >= PANG_VIS_Y0 + PANG_FB_H) continue;
            int src_y = flip ? (15 - y) : y;
            uint32_t *dst_row = &v->fb[(py - PANG_VIS_Y0) * PANG_FB_W];

            for (int x = 0; x < 16; x++) {
                int px = sx + x;
                if (px < PANG_VIS_X0 || px >= PANG_VIS_X0 + PANG_FB_W) continue;
                int src_x = flip ? (15 - x) : x;
                uint32_t half_off = (src_x >= 8) ? 32u : 0u;
                uint32_t off = spr_off + half_off + (uint32_t)(src_y * 2) + (uint32_t)((src_x & 7) >> 2);
                uint8_t pen = decode_4bpp_pix(v->sprites_rom[off],
                                              v->sprites_rom[0x20000u + off],
                                              src_x & 3);
                if (pen != 15u) {
                    dst_row[px - PANG_VIS_X0] = v->palette[pal_base + pen];
                }
            }
        }
    }
}

void pang_video_render_frame(PangVideo *v, const PangHW *hw) {
    update_palette(v, hw->paletteram);

    uint32_t bg = v->palette[0];
    for (int i = 0; i < PANG_FB_W * PANG_FB_H; i++) {
        v->fb[i] = bg;
    }

    draw_tilemap(v, hw);
    draw_sprites(v, hw);
}

int pang_video_save_ppm(const PangVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return 0;
    fprintf(fp, "P6\n%d %d\n255\n", PANG_FB_W, PANG_FB_H);
    uint8_t rgb[3];
    for (int i = 0; i < PANG_FB_W * PANG_FB_H; i++) {
        uint32_t c = v->fb[i];
        rgb[0] = (uint8_t)((c >> 16) & 0xFFu);
        rgb[1] = (uint8_t)((c >> 8) & 0xFFu);
        rgb[2] = (uint8_t)(c & 0xFFu);
        fwrite(rgb, 1, 3, fp);
    }
    fclose(fp);
    return 1;
}

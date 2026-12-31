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

/* Exact MAME resnet.cpp compute_res_net for M62:
 *   RES_NET_VCC_5V | RES_NET_VIN_TTL_OUT, rGnd=470, R={2200, 1000, 470, 220}
 */
static uint8_t m62_resnet_channel(uint8_t inputs) {
    static const double R[4] = { 2200.0, 1000.0, 470.0, 220.0 };
    const double vcc = 5.0;
    const double vOL = 0.05;
    const double vOH = 4.0;
    const double ttlHRes = 50.0;
    const double rGnd = 470.0;

    double rTotal = 1.0 / rGnd;
    double v = 0.0;
    for (int i = 0; i < 4; i++) {
        if (((inputs >> i) & 1u) == 0u) {
            rTotal += 1.0 / R[i];
            v += vOL / R[i];
        }
    }
    int open_col = ((v / rTotal) > vOH) ? 1 : 0;
    if (!open_col) {
        for (int i = 0; i < 4; i++) {
            if (((inputs >> i) & 1u) != 0u) {
                rTotal += 1.0 / (R[i] + ttlHRes);
                v += vOH / (R[i] + ttlHRes);
            }
        }
    }
    v = v / rTotal;
    if (v < 0.0) v = 0.0;
    int c = (int)(v * 255.0 / vcc + 0.4);
    if (c < 0) c = 0;
    if (c > 255) c = 255;
    return (uint8_t)c;
}

static void build_palettes(LdrunVideo *v) {
    uint8_t chr_rgb[256][3];
    uint8_t spr_rgb[256][3];
    uint32_t ymax = 1u;

    for (int i = 0; i < 256; i++) {
        chr_rgb[i][0] = m62_resnet_channel((uint8_t)(v->chr_prom[i + 0x000] & 0x0Fu));
        chr_rgb[i][1] = m62_resnet_channel((uint8_t)(v->chr_prom[i + 0x100] & 0x0Fu));
        chr_rgb[i][2] = m62_resnet_channel((uint8_t)(v->chr_prom[i + 0x200] & 0x0Fu));
        uint32_t cy = 299u * chr_rgb[i][0] + 587u * chr_rgb[i][1] + 114u * chr_rgb[i][2];
        if (cy > ymax) ymax = cy;

        spr_rgb[i][0] = m62_resnet_channel((uint8_t)(v->spr_prom[i + 0x000] & 0x0Fu));
        spr_rgb[i][1] = m62_resnet_channel((uint8_t)(v->spr_prom[i + 0x100] & 0x0Fu));
        spr_rgb[i][2] = m62_resnet_channel((uint8_t)(v->spr_prom[i + 0x200] & 0x0Fu));
        uint32_t sy = 299u * spr_rgb[i][0] + 587u * spr_rgb[i][1] + 114u * spr_rgb[i][2];
        if (sy > ymax) ymax = sy;
    }

    /* Exact MAME m62_v.cpp:137-173 m62_amplify_contrast */
    double contrast = 255000.0 / (double)ymax;
    for (int i = 0; i < 256; i++) {
        int cr = (int)(chr_rgb[i][0] * contrast + 0.5);
        int cg = (int)(chr_rgb[i][1] * contrast + 0.5);
        int cb = (int)(chr_rgb[i][2] * contrast + 0.5);
        if (cr > 255) cr = 255;
        if (cg > 255) cg = 255;
        if (cb > 255) cb = 255;
        v->chr_pal[i] = ((uint32_t)cr << 16) | ((uint32_t)cg << 8) | (uint32_t)cb;

        int sr = (int)(spr_rgb[i][0] * contrast + 0.5);
        int sg = (int)(spr_rgb[i][1] * contrast + 0.5);
        int sb = (int)(spr_rgb[i][2] * contrast + 0.5);
        if (sr > 255) sr = 255;
        if (sg > 255) sg = 255;
        if (sb > 255) sb = 255;
        v->spr_pal[i] = ((uint32_t)sr << 16) | ((uint32_t)sg << 8) | (uint32_t)sb;
    }
}

static void decode_gfx(LdrunVideo *v) {
    /* gfx1: 8x8x3 planar, 1024 tiles (plane offsets 0x0000, 0x2000, 0x4000) */
    for (int tile = 0; tile < 1024; tile++) {
        int base = tile * 8;
        for (int y = 0; y < 8; y++) {
            uint8_t p2 = v->gfx_chr[base + y + 0x0000];
            uint8_t p1 = v->gfx_chr[base + y + 0x2000];
            uint8_t p0 = v->gfx_chr[base + y + 0x4000];
            for (int x = 0; x < 8; x++) {
                int sh = 7 - x;
                uint8_t pix = (uint8_t)((((p0 >> sh) & 1u) << 2) |
                                        (((p1 >> sh) & 1u) << 1) |
                                        (((p2 >> sh) & 1u) << 0));
                v->chr_px[tile][y * 8 + x] = pix;
            }
        }
    }

    /* gfx2: 16x16x3 planar, 256 sprites (plane offsets 0x0000, 0x2000, 0x4000) */
    for (int spr = 0; spr < 256; spr++) {
        int base = spr * 32;
        for (int y = 0; y < 16; y++) {
            for (int x = 0; x < 16; x++) {
                int byte_off = base + y + ((x >> 3) ? 16 : 0);
                int sh = 7 - (x & 7);
                uint8_t b2 = (uint8_t)((v->gfx_spr[byte_off + 0x0000] >> sh) & 1u);
                uint8_t b1 = (uint8_t)((v->gfx_spr[byte_off + 0x2000] >> sh) & 1u);
                uint8_t b0 = (uint8_t)((v->gfx_spr[byte_off + 0x4000] >> sh) & 1u);
                v->spr_px[spr][y * 16 + x] = (uint8_t)((b0 << 2) | (b1 << 1) | b2);
            }
        }
    }
}

int ldrun_video_load_roms(LdrunVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    if (!load_exact(rom_dir, "lr-e-2d", &v->gfx_chr[0x0000], 0x2000)) return 0;
    if (!load_exact(rom_dir, "lr-e-2j", &v->gfx_chr[0x2000], 0x2000)) return 0;
    if (!load_exact(rom_dir, "lr-e-2f", &v->gfx_chr[0x4000], 0x2000)) return 0;

    if (!load_exact(rom_dir, "lr-b-4k", &v->gfx_spr[0x0000], 0x2000)) return 0;
    if (!load_exact(rom_dir, "lr-b-3n", &v->gfx_spr[0x2000], 0x2000)) return 0;
    if (!load_exact(rom_dir, "lr-b-4c", &v->gfx_spr[0x4000], 0x2000)) return 0;

    if (!load_exact(rom_dir, "lr-b-5p", v->spr_height_prom, sizeof(v->spr_height_prom))) return 0;
    if (!load_exact(rom_dir, "lr-e-3m", &v->chr_prom[0x000], 0x100)) return 0;
    if (!load_exact(rom_dir, "lr-e-3l", &v->chr_prom[0x100], 0x100)) return 0;
    if (!load_exact(rom_dir, "lr-e-3n", &v->chr_prom[0x200], 0x100)) return 0;
    if (!load_exact(rom_dir, "lr-b-1m", &v->spr_prom[0x000], 0x100)) return 0;
    if (!load_exact(rom_dir, "lr-b-1n", &v->spr_prom[0x100], 0x100)) return 0;
    if (!load_exact(rom_dir, "lr-b-1l", &v->spr_prom[0x200], 0x100)) return 0;

    build_palettes(v);
    decode_gfx(v);
    return 1;
}

static void draw_tilemap_pass(LdrunVideo *v, const uint8_t *tileram, int front_only) {
    /* Interleaved tileram at 0xD000-0xDFFF: 64x32 tiles of 8x8, visible x=64..447 */
    for (int py = 0; py < LDRUN_FB_H; py++) {
        int ty = py >> 3;
        int tile_y = py & 7;
        uint32_t *dst = &v->fb[py * LDRUN_FB_W];

        for (int px = 0; px < LDRUN_FB_W; px++) {
            int wx = (px + 64) & 511;
            int tx = wx >> 3;
            int tile_index = (ty << 6) | tx;
            uint8_t code_lo = tileram[tile_index << 1];
            uint8_t attr    = tileram[(tile_index << 1) | 1];
            uint8_t col     = (uint8_t)(attr & 0x1Fu);

            if (front_only && ((col >> 1) < 0x0Cu)) {
                continue;
            }
            uint32_t code = (uint32_t)code_lo | ((uint32_t)(attr & 0xC0u) << 2);
            int tile_x = wx & 7;
            if (attr & 0x20u) {
                tile_x = 7 - tile_x;
            }
            uint8_t pix = v->chr_px[code & 1023u][tile_y * 8 + tile_x];
            if (front_only && pix == 0u) {
                continue;
            }
            dst[px] = v->chr_pal[(col << 3) | pix];
        }
    }
}

static void draw_sprite_16x16(LdrunVideo *v, int code, int col, int flipx, int flipy, int sx, int sy) {
    const uint8_t *px_src = v->spr_px[code & 255];
    const uint32_t *pal = &v->spr_pal[(col & 0x0F) << 3];

    for (int y = 0; y < 16; y++) {
        int dy = sy + y;
        if (dy < 0 || dy >= LDRUN_FB_H) continue;
        int src_y = flipy ? (15 - y) : y;
        const uint8_t *row = &px_src[src_y * 16];
        uint32_t *dst = &v->fb[dy * LDRUN_FB_W];

        for (int x = 0; x < 16; x++) {
            int dx = sx + x;
            if (dx < 0 || dx >= LDRUN_FB_W) continue;
            int src_x = flipx ? (15 - x) : x;
            uint8_t pen = row[src_x];
            if (pen != 0u) {
                dst[dx] = pal[pen];
            }
        }
    }
}

static void draw_sprites_pass(LdrunVideo *v, const uint8_t *spr, uint8_t priority) {
    for (int offs = 0; offs < 256; offs += 8) {
        if ((spr[offs] & 0x10u) != priority) {
            continue;
        }
        int code  = (int)spr[offs + 4] | (((int)spr[offs + 5] & 0x07) << 8);
        int col   = (int)(spr[offs + 0] & 0x0Fu);
        int sx    = 256 * (spr[offs + 7] & 1) + spr[offs + 6];
        int sy    = 256 + 128 - 15 - (256 * (spr[offs + 3] & 1) + spr[offs + 2]);
        int flipx = (spr[offs + 5] & 0x40u) ? 1 : 0;
        int flipy = (spr[offs + 5] & 0x80u) ? 1 : 0;

        int i = (int)v->spr_height_prom[(code >> 5) & 0x1F];
        if (i == 1) {
            code &= ~1;
            sy -= 16;
        } else if (i == 2) {
            i = 3;
            code &= ~3;
            sy -= 3 * 16;
        }

        int incr = 1;
        if (flipy) {
            incr = -1;
            code += i;
        }
        do {
            draw_sprite_16x16(v, code + i * incr, col, flipx, flipy, sx - 64, sy + 16 * i);
            i--;
        } while (i >= 0);
    }
}

/* MAME m62_v.cpp:412-447 screen_update_ldrun (4-pass priority) */
void ldrun_video_render_frame(LdrunVideo *v, const Z80CPU *cpu, const LdrunHW *hw) {
    const uint8_t *tileram = &cpu->mem[0xD000];
    const uint8_t *spr     = hw->spriteram;

    /* Pass 1: Background tilemap (LAYER1) */
    draw_tilemap_pass(v, tileram, 0);
    /* Pass 2: Low-priority sprites ((attr & 0x10) == 0x00) */
    draw_sprites_pass(v, spr, 0x00u);
    /* Pass 3: Foreground tilemap (LAYER0: (col >> 1) >= 0x0C, pen != 0) */
    draw_tilemap_pass(v, tileram, 1);
    /* Pass 4: High-priority sprites ((attr & 0x10) == 0x10) */
    draw_sprites_pass(v, spr, 0x10u);

    if (hw->flipscreen) {
        int n = LDRUN_FB_W * LDRUN_FB_H;
        for (int i = 0; i < n / 2; i++) {
            uint32_t tmp = v->fb[i];
            v->fb[i] = v->fb[n - 1 - i];
            v->fb[n - 1 - i] = tmp;
        }
    }
}

int ldrun_video_save_ppm(const LdrunVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return 0;
    fprintf(fp, "P6\n%d %d\n255\n", LDRUN_FB_W, LDRUN_FB_H);
    for (int i = 0; i < LDRUN_FB_W * LDRUN_FB_H; i++) {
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

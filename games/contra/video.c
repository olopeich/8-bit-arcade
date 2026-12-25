#include "video.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open gfx/prom ROM: %s\n", path);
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

static int load_gfx_chip(ContraVideo *v, int chip, const char *rom_dir,
                         const char *rom_even, const char *rom_odd) {
    uint8_t *half_e = (uint8_t *)malloc(0x40000u);
    uint8_t *half_o = (uint8_t *)malloc(0x40000u);
    if (!half_e || !half_o) {
        free(half_e);
        free(half_o);
        return 0;
    }
    if (!load_exact(rom_dir, rom_even, half_e, 0x40000u) ||
        !load_exact(rom_dir, rom_odd,  half_o, 0x40000u)) {
        free(half_e);
        free(half_o);
        return 0;
    }

    /* LOAD16_BYTE interleave + gfx_8x8x4_packed_msb decode (32 bytes/tile) */
    for (int t = 0; t < CONTRA_TILES_PER_CHIP; t++) {
        int base = t * 32;
        uint8_t *dst = v->gfx[chip][t];
        for (int row = 0; row < 8; row++) {
            int off = base + row * 4;
            for (int bx = 0; bx < 4; bx++) {
                int i = off + bx;
                uint8_t b = (i & 1) ? half_o[i >> 1] : half_e[i >> 1];
                dst[row * 8 + bx * 2]     = (uint8_t)((b >> 4) & 0x0Fu);
                dst[row * 8 + bx * 2 + 1] = (uint8_t)(b & 0x0Fu);
            }
        }
    }

    free(half_e);
    free(half_o);
    return 1;
}

int contra_video_load_roms(ContraVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    if (!load_gfx_chip(v, 0, rom_dir, "633e04.7d",  "633e05.7f") ||
        !load_gfx_chip(v, 1, rom_dir, "633e06.16d", "633e07.16f")) {
        return 0;
    }
    if (!load_exact(rom_dir, "633e08.10g", v->proms[0], 256u) ||
        !load_exact(rom_dir, "633e09.12g", v->proms[1], 256u) ||
        !load_exact(rom_dir, "633f10.18g", v->proms[2], 256u) ||
        !load_exact(rom_dir, "633f11.20g", v->proms[3], 256u)) {
        return 0;
    }
    for (int p = 0; p < 4; p++) {
        for (int i = 0; i < 256; i++) {
            v->proms[p][i] &= 0x0Fu;
        }
    }
    return 1;
}

static uint32_t decode_xbgr555(uint16_t val) {
    uint32_t r = (uint32_t)(val & 0x1Fu);
    uint32_t g = (uint32_t)((val >> 5) & 0x1Fu);
    uint32_t b = (uint32_t)((val >> 10) & 0x1Fu);
    r = (r << 3) | (r >> 2);
    g = (g << 3) | (g >> 2);
    b = (b << 3) | (b >> 2);
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static void draw_tilemap(const ContraVideo *v, uint32_t *nat, const uint32_t pal_rgb[128],
                         int chip, const uint8_t *cram, const uint8_t *vram,
                         const uint8_t ctrl[8], int scrollx, int scrolly,
                         int clip_min_x, int clip_max_x, int is_tx, int opaque, int flip) {
    uint8_t ctrl_3 = ctrl[3];
    uint8_t ctrl_4 = ctrl[4];
    uint8_t ctrl_5 = ctrl[5];
    uint8_t ctrl_6 = ctrl[6];
    int bit0 = (ctrl_5 >> 0) & 3;
    int bit1 = (ctrl_5 >> 2) & 3;
    int bit2 = (ctrl_5 >> 4) & 3;
    int bit3 = (ctrl_5 >> 6) & 3;
    int mask = (ctrl_4 >> 4) & 0x0F;
    int col_base = (ctrl_6 & 0x30) * 2 + 16;
    int clut = (chip << 1) | 1;

    for (int ny = 0; ny < CONTRA_NAT_H; ny++) {
        int my = ny + 16;
        int ty_px = (flip ? (255 - my + scrolly) : (my + scrolly)) & 255;
        int ty = ty_px >> 3;
        int py = ty_px & 7;
        uint32_t *row_dst = &nat[ny * CONTRA_NAT_W];

        for (int mx = clip_min_x; mx <= clip_max_x; mx++) {
            int tx_px = (flip ? (279 - mx + scrollx) : (mx + scrollx)) & 255;
            int tx = tx_px >> 3;
            int px_i = tx_px & 7;
            int tidx = (ty << 5) | tx;

            uint8_t attr = cram[tidx];
            int bank = (((attr >> (bit3 + 3)) & 1) << 3) |
                       (((attr >> (bit2 + 3)) & 1) << 2) |
                       (((attr >> (bit1 + 3)) & 1) << 1) |
                       ((attr >> (bit0 + 3)) & 1);
            if (!is_tx) {
                bank = (bank & ~mask) | (ctrl_4 & mask);
                bank = ((attr & 0x80) >> 7) | (bank << 1) | ((ctrl_3 & 0x01) << 5);
            } else {
                bank = ((attr & 0x80) >> 7) | (bank << 1);
            }

            int code = (vram[tidx] + (bank << 8)) & (CONTRA_TILES_PER_CHIP - 1);
            uint8_t pix = v->gfx[chip][code][(py << 3) | px_i];
            if (!opaque && pix == 0u) {
                continue;
            }
            int color = col_base + (attr & 7);
            int pal = (color >> 4) & 7;
            int lut_i = ((color & 0x0F) << 4) | pix;
            uint8_t ctab = (uint8_t)((pal << 4) | v->proms[clut][lut_i]);
            row_dst[mx] = pal_rgb[ctab];
        }
    }
}

static void draw_sprites(const ContraVideo *v, uint32_t *nat, const uint32_t pal_rgb[128],
                         int chip, const uint8_t spr_buf[0x800], const uint8_t ctrl[8],
                         int clip_min_x, int clip_max_x, int flip) {
    static const int x_offset[4] = { 0x0, 0x1, 0x4, 0x5 };
    static const int y_offset[4] = { 0x0, 0x2, 0x8, 0xA };
    const int MAX_SPRITE_BLOCKS = 264;
    const int SPRITE_FORMAT_SIZE = 5;
    const int MAX_SPRITES = 0x800 / SPRITE_FORMAT_SIZE;

    int num_sprites = 0;
    int sprite_blocks = 0;
    while (sprite_blocks < MAX_SPRITE_BLOCKS && num_sprites < MAX_SPRITES) {
        uint8_t attr = spr_buf[num_sprites * SPRITE_FORMAT_SIZE + 4];
        switch (attr & 0x0Eu) {
            case 0x02u:
            case 0x04u: sprite_blocks += 2;  break;
            case 0x00u: sprite_blocks += 4;  break;
            case 0x08u: sprite_blocks += 16; break;
            default:    sprite_blocks += 1;  break;
        }
        num_sprites++;
    }

    int clut = chip << 1;
    int col_bank = (ctrl[6] & 0x30) << 1;
    int spr_dx = flip ? 16 : 40;

    for (int i = 0; i < num_sprites; i++) {
        const uint8_t *src = &spr_buf[i * SPRITE_FORMAT_SIZE];
        int number = src[0];
        int sprite_bank = src[1] & 0x0F;
        int sx = src[3];
        int sy = src[2];
        uint8_t attr = src[4];
        int xflip = (attr & 0x10u) != 0u;
        int yflip = (attr & 0x20u) != 0u;
        int color = ((src[1] & 0xF0) >> 4) + col_bank;
        int pal = (color >> 4) & 7;
        int lut_base = (color & 0x0F) << 4;

        if (attr & 0x01u) sx -= 256;
        if (sy >= 240) sy -= 256;
        sx += spr_dx;

        number += ((sprite_bank & 3) << 8) + ((attr & 0xC0) << 4);
        number = (number << 2) + ((sprite_bank >> 2) & 3);

        int width, height;
        switch (attr & 0x0Eu) {
            case 0x06u: width = 1; height = 1; break;
            case 0x02u: width = 2; height = 1; number &= ~1; break;
            case 0x04u: width = 1; height = 2; number &= ~2; break;
            case 0x00u: width = 2; height = 2; number &= ~3; break;
            case 0x08u: width = 4; height = 4; number &= ~0x0F; break;
            default:    width = 1; height = 1; break;
        }

        for (int y = 0; y < height; y++) {
            for (int x = 0; x < width; x++) {
                int ex = xflip ? (width - 1 - x) : x;
                int ey = yflip ? (height - 1 - y) : y;
                int code = (number + x_offset[ex] + y_offset[ey]) & (CONTRA_TILES_PER_CHIP - 1);
                const uint8_t *tile = v->gfx[chip][code];

                int fx = flip ? !xflip : xflip;
                int fy = flip ? !yflip : yflip;
                int destx = flip ? (248 - (sx + x * 8)) : (sx + x * 8);
                int desty = flip ? (248 - (sy + y * 8)) : (sy + y * 8);

                for (int py = 0; py < 8; py++) {
                    int dy = desty + py;
                    if (dy < 16 || dy > 239) {
                        continue;
                    }
                    int tpy = fy ? (7 - py) : py;
                    uint32_t *row_dst = &nat[(dy - 16) * CONTRA_NAT_W];
                    for (int px_i = 0; px_i < 8; px_i++) {
                        int dx = destx + px_i;
                        if (dx < clip_min_x || dx > clip_max_x) {
                            continue;
                        }
                        int tpx = fx ? (7 - px_i) : px_i;
                        uint8_t pix = tile[(tpy << 3) | tpx];
                        uint8_t pval = v->proms[clut][lut_base | pix];
                        if (pval == 0u) {
                            continue;
                        }
                        uint8_t ctab = (uint8_t)((pal << 4) | pval);
                        row_dst[dx] = pal_rgb[ctab];
                    }
                }
            }
        }
    }
}

void contra_video_render(ContraVideo *v, const uint8_t *cpu_mem, const ContraHW *hw) {
    uint32_t pal_rgb[128];
    const uint8_t *pram = &cpu_mem[0x0C00];
    for (int i = 0; i < 128; i++) {
        uint16_t entry = (uint16_t)pram[i * 2] | ((uint16_t)pram[i * 2 + 1] << 8);
        pal_rgb[i] = decode_xbgr555(entry);
    }

    int flip = (hw->state.k007121_ctrl[0][7] & 0x08u) != 0u;
    int clip0_min = flip ? 0   : 40;
    int clip0_max = flip ? 239 : 279;
    int clip1_min = flip ? 240 : 0;
    int clip1_max = flip ? 279 : 39;

    /* Background fill: contra.cpp:355-356 */
    int bgpen = (hw->state.k007121_ctrl[1][6] & 0x30) * 2 + 16;
    uint8_t bg_idx = (uint8_t)((bgpen & 0x70) | (v->proms[3][0] & 0x0Fu));
    uint32_t bg_col = pal_rgb[bg_idx];
    for (int i = 0; i < CONTRA_NAT_W * CONTRA_NAT_H; i++) {
        v->nat[i] = bg_col;
    }

    int sx0 = (int)hw->state.k007121_ctrl[0][0] - 40;
    int sy0 = (int)hw->state.k007121_ctrl[0][2];
    int sx1 = (int)hw->state.k007121_ctrl[1][0] - 40;
    int sy1 = (int)hw->state.k007121_ctrl[1][2];

    /* Draw order from contra.cpp:382-386 */
    draw_tilemap(v, v->nat, pal_rgb, 1, &cpu_mem[0x4000], &cpu_mem[0x4400],
                 hw->state.k007121_ctrl[1], sx1, sy1, clip0_min, clip0_max, 0, 1, flip);
    draw_tilemap(v, v->nat, pal_rgb, 0, &cpu_mem[0x2000], &cpu_mem[0x2400],
                 hw->state.k007121_ctrl[0], sx0, sy0, clip0_min, clip0_max, 0, 0, flip);
    draw_sprites(v, v->nat, pal_rgb, 0, hw->state.sprite_buf[0],
                 hw->state.k007121_ctrl[0], clip0_min, clip0_max, flip);
    draw_sprites(v, v->nat, pal_rgb, 1, hw->state.sprite_buf[1],
                 hw->state.k007121_ctrl[1], clip0_min, clip0_max, flip);
    draw_tilemap(v, v->nat, pal_rgb, 0, &cpu_mem[0x2800], &cpu_mem[0x2C00],
                 hw->state.k007121_ctrl[0], 0, 0, clip1_min, clip1_max, 1, 0, flip);

    /* ROT90 clockwise blit: native 280x224 -> vertical 224x280 */
    for (int ny = 0; ny < CONTRA_NAT_H; ny++) {
        int dst_x = (CONTRA_NAT_H - 1) - ny;
        const uint32_t *src = &v->nat[ny * CONTRA_NAT_W];
        for (int mx = 0; mx < CONTRA_NAT_W; mx++) {
            v->fb[mx * CONTRA_FB_W + dst_x] = src[mx];
        }
    }
}

int contra_video_save_ppm(const ContraVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", CONTRA_FB_W, CONTRA_FB_H);
    uint8_t row[CONTRA_FB_W * 3];
    for (int y = 0; y < CONTRA_FB_H; y++) {
        for (int x = 0; x < CONTRA_FB_W; x++) {
            uint32_t px = v->fb[y * CONTRA_FB_W + x];
            row[x * 3 + 0] = (uint8_t)((px >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((px >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(px & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

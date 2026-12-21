#include "video.h"

#include <stdio.h>
#include <string.h>

/* Exact resistor-network model from MAME src/emu/video/resnet.cpp
 * configured with dkong_net_info and dkong_net_bck_info (dkong_v.cpp:74-92).
 */
static int compute_dkong_res_net(int inputs, int channel, int is_bck) {
    static const double R_rg[3] = { 1000.0, 470.0, 220.0 };
    static const double R_b[2]  = {  470.0, 220.0 };

    const double vcc     = 5.0;
    const double vBias   = 5.0;
    const double vOL     = 0.05; /* TTL_VOL */
    const double vOH     = 4.0;  /* TTL_VOH */
    const double ttlHRes = 50.0;

    double rBias = (channel == 2) ? 680.0 : 470.0;
    double minout = (channel == 2) ? 0.0 : 0.7; /* DARLINGTON vs EMITTER */
    double cut    = (channel == 2) ? 0.7 : 0.0;
    int num       = is_bck ? 0 : ((channel == 2) ? 2 : 3);
    const double *R = (channel == 2) ? R_b : R_rg;

    double rTotal = 0.0;
    double v = 0.0;

    /* Pass 1: low inputs */
    for (int i = 0; i < num; i++) {
        int level = (inputs >> i) & 1;
        if (!level && R[i] != 0.0) {
            rTotal += 1.0 / R[i];
            v += vOL / R[i];
        }
    }

    /* Pullup bias resistor */
    rTotal += 1.0 / rBias;
    v += vBias / rBias;

    int open_col = (v / rTotal > vOH) ? 1 : 0;

    /* Pass 2: high inputs */
    if (!open_col) {
        for (int i = 0; i < num; i++) {
            int level = (inputs >> i) & 1;
            if (level && R[i] != 0.0) {
                rTotal += 1.0 / (R[i] + ttlHRes);
                v += vOH / (R[i] + ttlHRes);
            }
        }
    }

    v = v / rTotal;
    v -= cut;
    if (v < minout) v = minout;

    /* RES_NET_MONITOR_SANYO_EZV20 */
    v = vcc - v;
    v -= 0.7;
    if (v < 0.0) v = 0.0;
    if (v > vcc - 1.4) v = vcc - 1.4;
    v = (v / (vcc - 1.4)) * vcc;

    int val = (int)(v * 255.0 / vcc + 0.4);
    if (val < 0) val = 0;
    if (val > 255) val = 255;
    return val;
}

static void build_palette(DkongVideo *v, const uint8_t *proms) {
    uint8_t rgb[256][3];
    int max_val = 0;

    for (int i = 0; i < 256; i++) {
        int r, g, b;
        if ((i & 0x03) == 0x00) {
            /* NOR => CS=1 => tri-state real black */
            r = compute_dkong_res_net(1, 0, 1);
            g = compute_dkong_res_net(1, 1, 1);
            b = compute_dkong_res_net(1, 2, 1);
        } else {
            int r_in = (proms[i + 256] >> 1) & 0x07;
            int g_in = ((proms[i + 256] << 2) & 0x04) | ((proms[i] >> 2) & 0x03);
            int b_in = proms[i] & 0x03;
            r = compute_dkong_res_net(r_in, 0, 0);
            g = compute_dkong_res_net(g_in, 1, 0);
            b = compute_dkong_res_net(b_in, 2, 0);
        }
        rgb[i][0] = (uint8_t)r;
        rgb[i][1] = (uint8_t)g;
        rgb[i][2] = (uint8_t)b;
        if (r > max_val) max_val = r;
        if (g > max_val) max_val = g;
        if (b > max_val) max_val = b;
    }

    /* palette.palette()->normalize_range(0, 255) */
    for (int i = 0; i < 256; i++) {
        int r = rgb[i][0];
        int g = rgb[i][1];
        int b = rgb[i][2];
        if (max_val > 0 && max_val < 255) {
            r = (int)((double)r * 255.0 / (double)max_val + 0.5);
            g = (int)((double)g * 255.0 / (double)max_val + 0.5);
            b = (int)((double)b * 255.0 / (double)max_val + 0.5);
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
        }
        v->palette[i] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }

    memcpy(v->color_codes, proms + 512, 256);
}

static void decode_tiles(DkongVideo *v, const uint8_t *gfx1) {
    /* gfx_8x8x2_planar: plane 0 (MSB) at +0x0800, plane 1 (LSB) at +0x0000 */
    for (int t = 0; t < 256; t++) {
        for (int y = 0; y < 8; y++) {
            uint8_t lo = gfx1[0x0000 + t * 8 + y];
            uint8_t hi = gfx1[0x0800 + t * 8 + y];
            for (int x = 0; x < 8; x++) {
                int shift = 7 - x;
                v->tiles[t][y][x] = (uint8_t)((((hi >> shift) & 1u) << 1) | ((lo >> shift) & 1u));
            }
        }
    }
}

static void decode_sprites(DkongVideo *v, const uint8_t *gfx2) {
    /* spritelayout (dkong.cpp:1675-1684):
     *   16x16, 128 sprites, 2 bpp
     *   plane 0 (MSB) at +0x1000, plane 1 (LSB) at +0x0000
     *   left half (x=0..7) at +0x0000, right half (x=8..15) at +0x0800
     */
    for (int s = 0; s < 128; s++) {
        for (int y = 0; y < 16; y++) {
            for (int x = 0; x < 16; x++) {
                int half = (x < 8) ? 0x0000 : 0x0800;
                int shift = 7 - (x & 7);
                uint8_t lo = gfx2[0x0000 + half + s * 16 + y];
                uint8_t hi = gfx2[0x1000 + half + s * 16 + y];
                v->sprites[s][y][x] = (uint8_t)((((hi >> shift) & 1u) << 1) | ((lo >> shift) & 1u));
            }
        }
    }
}

void dkong_video_init(DkongVideo *v, const uint8_t *gfx1, const uint8_t *gfx2, const uint8_t *proms) {
    memset(v, 0, sizeof(*v));
    decode_tiles(v, gfx1);
    decode_sprites(v, gfx2);
    build_palette(v, proms);
}

static int load_file_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open video ROM: %s\n", path);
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

int dkong_video_load_roms(DkongVideo *v, const char *rom_dir) {
    uint8_t gfx1[0x1000];
    uint8_t gfx2[0x2000];
    uint8_t proms[0x0300];

    if (!load_file_exact(rom_dir, "v_5h_b.bin", &gfx1[0x0000], 0x0800) ||
        !load_file_exact(rom_dir, "v_3pt.bin",  &gfx1[0x0800], 0x0800) ||
        !load_file_exact(rom_dir, "l_4m_b.bin", &gfx2[0x0000], 0x0800) ||
        !load_file_exact(rom_dir, "l_4n_b.bin", &gfx2[0x0800], 0x0800) ||
        !load_file_exact(rom_dir, "l_4r_b.bin", &gfx2[0x1000], 0x0800) ||
        !load_file_exact(rom_dir, "l_4s_b.bin", &gfx2[0x1800], 0x0800) ||
        !load_file_exact(rom_dir, "c-2k.bpr",   &proms[0x0000], 0x0100) ||
        !load_file_exact(rom_dir, "c-2j.bpr",   &proms[0x0100], 0x0100) ||
        !load_file_exact(rom_dir, "v-5e.bpr",   &proms[0x0200], 0x0100)) {
        return 0;
    }

    dkong_video_init(v, gfx1, gfx2, proms);
    return 1;
}

void dkong_video_render_frame(DkongVideo *v, const Z80CPU *cpu, const DkongHW *hw) {
    const uint8_t *vram = &cpu->mem[0x7400];
    const uint8_t *sram = &cpu->mem[0x7000];
    const int flip = hw->flipscreen & 1;
    const int pal_bank = hw->palette_bank & 3;
    const int spr_bank = hw->sprite_bank & 1;

    /* 1. Render 32x32 background tilemap over visible scanlines 16..239 */
    for (int ny = 0; ny < DKONG_NATIVE_H; ny++) {
        int scanline = DKONG_VIS_Y0 + ny;
        int ty_src = flip ? (255 - scanline) : scanline;
        int row = ty_src >> 3;
        int py = ty_src & 7;
        uint32_t *dst_row = &v->native_fb[ny * DKONG_NATIVE_W];

        for (int col = 0; col < 32; col++) {
            int map_col = flip ? (31 - col) : col;
            int tile_index = row * 32 + map_col;
            uint8_t code = vram[tile_index];
            int color = (v->color_codes[(tile_index & 31) + 32 * (tile_index / 128)] & 0x0F) + 16 * pal_bank;
            int base_pen = (color * 4) & 0xFF;
            const uint8_t *trow = v->tiles[code][py];

            if (!flip) {
                for (int px = 0; px < 8; px++) {
                    dst_row[col * 8 + px] = v->palette[(base_pen + trow[px]) & 0xFF];
                }
            } else {
                for (int px = 0; px < 8; px++) {
                    dst_row[col * 8 + px] = v->palette[(base_pen + trow[7 - px]) & 0xFF];
                }
            }
        }
    }

    /* 2. Render sprites per scanline with 16-sprites-per-line hardware limit (dkong_v.cpp:526-630) */
    const int base_offs = spr_bank << 9;
    const int add_y = flip ? 0xF7 : 0xF9;
    const int add_x = 0xF7;

    for (int ny = 0; ny < DKONG_NATIVE_H; ny++) {
        int scanline = DKONG_VIS_Y0 + ny;
        int scanline_vf = (scanline - 1) & 0xFF;
        if (flip) {
            scanline_vf ^= 0xFF;
        }
        uint32_t *dst_row = &v->native_fb[ny * DKONG_NATIVE_W];
        int num_sprt = 0;

        for (int offs = base_offs; num_sprt < 16 && offs < base_offs + 0x200; offs += 4) {
            int spr_y = sram[offs];
            int sum = spr_y + add_y + 1 + scanline_vf;
            if ((sum & 0xF0) != 0xF0) {
                continue;
            }

            int attr1 = sram[offs + 1];
            int attr2 = sram[offs + 2];
            int code  = ((attr1 & 0x7F) + ((attr2 & 0x40) << 1)) & 0x7F;
            int color = (attr2 & 0x0F) + 16 * pal_bank;
            int flipx = (attr2 & 0x80) != 0;
            int flipy = (attr1 & 0x80) != 0;

            int x = (sram[offs + 3] + add_x + 1) & 0xFF;
            if (flip) {
                x = (x ^ 0xFF) - 15;
                flipx = !flipx;
            }

            int row = sum & 0x0F;
            int src_y = flipy ? (15 - row) : row;
            int base_pen = (color * 4) & 0xFF;
            const uint8_t *srow = v->sprites[code][src_y];

            for (int px_i = 0; px_i < 16; px_i++) {
                int src_x = flipx ? (15 - px_i) : px_i;
                uint8_t pen = srow[src_x];
                if (pen != 0) {
                    int dx = (x + px_i) & 0xFF; /* 8-bit wraparound */
                    dst_row[dx] = v->palette[(base_pen + pen) & 0xFF];
                }
            }

            num_sprt++;
        }
    }

    /* 3. Rotate native 256x224 -> vertical ROT270 224x256 */
    for (int ny = 0; ny < DKONG_NATIVE_H; ny++) {
        const uint32_t *src_row = &v->native_fb[ny * DKONG_NATIVE_W];
        int out_x = ny;
        for (int nx = 0; nx < DKONG_NATIVE_W; nx++) {
            int out_y = 255 - nx;
            v->fb[out_y * DKONG_FB_W + out_x] = src_row[nx];
        }
    }
}

int dkong_video_save_ppm(const DkongVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to write PPM: %s\n", path);
        return 0;
    }

    fprintf(fp, "P6\n%d %d\n255\n", DKONG_FB_W, DKONG_FB_H);
    uint8_t row_rgb[DKONG_FB_W * 3];
    for (int y = 0; y < DKONG_FB_H; y++) {
        const uint32_t *src = &v->fb[y * DKONG_FB_W];
        for (int x = 0; x < DKONG_FB_W; x++) {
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

#include "video.h"

#include <stdio.h>
#include <string.h>

/* Exact resistor-network model from MAME src/emu/video/resnet.cpp
 * configured with tpp1_bak_mb7051_net_info / txt_mb7051_net_info / obj_mb7052_net_info
 * (mamedev/src/mame/nintendo/popeye_v.cpp:85-126).
 *
 * All channels use:
 *   RES_NET_VCC_5V | RES_NET_VBIAS_5V | RES_NET_VIN_TTL_OUT | RES_NET_MONITOR_SANYO_EZV20
 *   Per-channel RES_NET_AMP_DARLINGTON (minout = 0.7, cut = 0.0)
 */
static uint8_t compute_sanyo_res_net(int inputs, int channel, int is_bg) {
    static const double R_txt_rg[3] = { 1000.0, 470.0, 220.0 };
    static const double R_txt_b[2]  = {  470.0, 220.0 };
    static const double R_bg_rg[3]  = { 1200.0, 680.0, 470.0 };
    static const double R_bg_b[2]   = {  680.0, 470.0 };

    const double vcc     = 5.0;
    const double vBias   = 5.0;
    const double vOL     = 0.05;
    const double vOH     = 4.0;
    const double ttlHRes = 50.0;
    const double minout  = 0.7;

    double rBias = (channel == 2) ? 680.0 : 470.0;
    int num      = (channel == 2) ? 2 : 3;
    const double *R = is_bg
        ? ((channel == 2) ? R_bg_b  : R_bg_rg)
        : ((channel == 2) ? R_txt_b : R_txt_rg);

    double rTotal = 0.0;
    double v = 0.0;

    /* Pass 1: low inputs */
    for (int i = 0; i < num; i++) {
        if (((inputs >> i) & 1) == 0 && R[i] != 0.0) {
            rTotal += 1.0 / R[i];
            v += vOL / R[i];
        }
    }

    /* Pull-up bias resistor */
    rTotal += 1.0 / rBias;
    v += vBias / rBias;

    int open_col = (v / rTotal > vOH) ? 1 : 0;

    /* Pass 2: high inputs */
    if (!open_col) {
        for (int i = 0; i < num; i++) {
            if (((inputs >> i) & 1) != 0 && R[i] != 0.0) {
                rTotal += 1.0 / (R[i] + ttlHRes);
                v += vOH / (R[i] + ttlHRes);
            }
        }
    }

    rTotal = 1.0 / rTotal;
    v *= rTotal;
    if (v < minout) v = minout;

    /* RES_NET_MONITOR_SANYO_EZV20 */
    v = vcc - v;
    v -= 0.7;
    if (v < 0.0) v = 0.0;
    if (v > vcc - 1.4) v = vcc - 1.4;
    v = (v / (vcc - 1.4)) * vcc;

    int out = (int)(v * 255.0 / vcc + 0.4);
    if (out < 0) out = 0;
    if (out > 255) out = 255;
    return (uint8_t)out;
}

static uint32_t decode_prom_entry(uint8_t entry, int is_bg) {
    uint8_t r = compute_sanyo_res_net((entry >> 0) & 0x07, 0, is_bg);
    uint8_t g = compute_sanyo_res_net((entry >> 3) & 0x07, 1, is_bg);
    uint8_t b = compute_sanyo_res_net((entry >> 6) & 0x03, 2, is_bg);
    return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void build_palettes(PopeyeVideo *v) {
    /* tpp1_state::tnx1_palette (popeye_v.cpp:129-135):
     * Two of the char PROM address pins are tied together.
     */
    for (int i = 0; i < 0x20; i++) {
        int color = (i & 0x0F) | ((i & 0x08) << 1);
        v->prom_char[i] = v->prom_char[color];
    }

    for (int bank = 0; bank < 2; bank++) {
        for (int i = 0; i < 16; i++) {
            v->pal_bg[bank][i]   = decode_prom_entry(v->prom_bg[bank * 16 + i], 1);
            v->pal_char[bank][i] = decode_prom_entry(v->prom_char[bank * 16 + i], 0);
        }
    }

    for (int bank = 0; bank < 8; bank++) {
        for (int i = 0; i < 32; i++) {
            v->pal_spr[bank][i] = decode_prom_entry(v->prom_spr[bank * 32 + i], 0);
        }
    }
}

static void decode_chars(PopeyeVideo *v, const uint8_t *gfx1) {
    /* charlayout (popeye.cpp:492-500):
     *   8x8, 256 chars, 1 bpp, X offsets {7,6,5,4,3,2,1,0} -> bit 0 is leftmost pixel
     */
    for (int c = 0; c < 256; c++) {
        for (int y = 0; y < 8; y++) {
            uint8_t row = gfx1[c * 8 + y];
            for (int x = 0; x < 8; x++) {
                v->chars[c][y][x] = (uint8_t)((row >> x) & 1u);
            }
        }
    }
}

static void decode_sprites(PopeyeVideo *v, const uint8_t *gfx2) {
    /* spritelayout (popeye.cpp:502-514):
     *   16x16, 512 sprites, 2 bpp
     *   plane 0 (MSB, bit 1) at +0x0000, plane 1 (LSB, bit 0) at +0x4000
     *   left half (x=0..7) at +0x2000, right half (x=8..15) at +0x0000
     *   X bits reversed ({7..0} -> bit 0 is leftmost in each 8-pixel half)
     *   Y rows reversed (15*8 .. 0*8)
     */
    for (int s = 0; s < 512; s++) {
        for (int y = 0; y < 16; y++) {
            int src_y = 15 - y;
            uint8_t p0_l = gfx2[0x0000 + 0x2000 + s * 16 + src_y];
            uint8_t p0_r = gfx2[0x0000 + 0x0000 + s * 16 + src_y];
            uint8_t p1_l = gfx2[0x4000 + 0x2000 + s * 16 + src_y];
            uint8_t p1_r = gfx2[0x4000 + 0x0000 + s * 16 + src_y];
            for (int x = 0; x < 8; x++) {
                uint8_t msb = (uint8_t)((p0_l >> x) & 1u);
                uint8_t lsb = (uint8_t)((p1_l >> x) & 1u);
                v->sprites[s][y][x] = (uint8_t)((msb << 1) | lsb);
            }
            for (int x = 0; x < 8; x++) {
                uint8_t msb = (uint8_t)((p0_r >> x) & 1u);
                uint8_t lsb = (uint8_t)((p1_r >> x) & 1u);
                v->sprites[s][y][x + 8] = (uint8_t)((msb << 1) | lsb);
            }
        }
    }
}

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open ROM: %s\n", path);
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

int popeye_video_load_roms(PopeyeVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));

    /* gfx1: tpp2-v.5n is 4 KB; hardware uses ONLY second half (0x0800..0x0FFF). */
    uint8_t gfx1_full[0x1000];
    if (!load_exact(rom_dir, "tpp2-v.5n", gfx1_full, sizeof(gfx1_full))) return 0;
    decode_chars(v, gfx1_full + 0x0800);

    uint8_t gfx2[0x8000];
    if (!load_exact(rom_dir, "tpp2-v.1e", gfx2 + 0x0000, 0x2000)) return 0;
    if (!load_exact(rom_dir, "tpp2-v.1f", gfx2 + 0x2000, 0x2000)) return 0;
    if (!load_exact(rom_dir, "tpp2-v.1j", gfx2 + 0x4000, 0x2000)) return 0;
    if (!load_exact(rom_dir, "tpp2-v.1k", gfx2 + 0x6000, 0x2000)) return 0;
    decode_sprites(v, gfx2);

    if (!load_exact(rom_dir, "tpp2-c.4a", v->prom_bg, 0x0020)) return 0;
    if (!load_exact(rom_dir, "tpp2-c.3a", v->prom_char, 0x0020)) return 0;

    uint8_t spr_lo[0x0100];
    uint8_t spr_hi[0x0100];
    if (!load_exact(rom_dir, "tpp2-c.5b", spr_lo, sizeof(spr_lo))) return 0;
    if (!load_exact(rom_dir, "tpp2-c.5a", spr_hi, sizeof(spr_hi))) return 0;
    for (int i = 0; i < 256; i++) {
        v->prom_spr[i] = (uint8_t)((spr_lo[i] & 0x0Fu) | ((spr_hi[i] & 0x0Fu) << 4));
    }

    build_palettes(v);
    return 1;
}

typedef struct {
    int      row;
    int      sx;
    uint16_t code;
    uint8_t  color;
    uint8_t  flipx;
    uint8_t  flipy;
} PopeyeSprAttr;

void popeye_video_render_frame(PopeyeVideo *v, const Z80CPU *cpu, const PopeyeHW *hw) {
    const int flip = hw->flip_screen ? 1 : 0;
    const uint32_t *bg_pal  = v->pal_bg[(hw->palette_bank & 0x08u) ? 1 : 0];
    const uint32_t *chr_pal = v->pal_char[(hw->palette_bank & 0x08u) ? 1 : 0];
    const uint32_t *spr_pal = v->pal_spr[hw->palette_bank & 0x07u];

    /* Visible area: x = 0..511, y = 32..479 (512x448) */
    for (int out_y = 0; out_y < POPEYE_FB_H; out_y++) {
        const int y = out_y + 32;
        uint32_t *fb_row = &v->fb[out_y * POPEYE_FB_W];

        /* Layer 1: Background (tpp2_state::draw_background, popeye_v.cpp:365-378) */
        const uint16_t rovi = (uint16_t)((flip ? ((y >> 1) ^ 0xFF) : (y >> 1)) + hw->background_scroll[1]);
        const int shift = (rovi & 0x80u) ? 4 : 0;
        const int show_bg = (rovi & 0x100u) ? 1 : 0;
        const uint16_t row_base = show_bg ? (uint16_t)(((rovi >> 1) & 0x3Fu) << 6) : 0u;
        for (int x = 0; x < POPEYE_FB_W; x++) {
            uint8_t roh = (uint8_t)(0x38u + (x >> 1) + hw->background_scroll[0]);
            uint16_t idx = show_bg ? (uint16_t)(row_base | ((roh >> 2) & 0x3Fu)) : 0u;
            uint8_t pen = (uint8_t)((hw->background_ram[idx] >> shift) & 0x0Fu);
            fb_row[x] = bg_pal[pen];
        }

        /* Layer 2: Sprites (tnx1_state::draw_sprites, popeye_v.cpp:251-329) */
        PopeyeSprAttr attrs[64];
        memset(attrs, 0, sizeof(attrs));

        for (int offs = 4; offs < 0x280; offs += 4) {
            int sy = 0x200 - ((int)hw->sprite_ram[offs + 1] * 2);
            int row = y - sy;
            if (flip) {
                sy ^= 0x1FF;
                row = sy - y;
            }
            if (row >= 0 && row < 16) {
                PopeyeSprAttr *a = &attrs[hw->sprite_ram[offs] >> 2];
                a->sx    = (int)hw->sprite_ram[offs] * 2;
                a->row   = row;
                a->code  = (uint16_t)((((int)(hw->sprite_ram[offs + 2] & 0x7Fu)
                                      + ((int)(hw->sprite_ram[offs + 3] & 0x10u) << 3)
                                      + ((int)(hw->sprite_ram[offs + 3] & 0x04u) << 6)) ^ 0x1FF) & 0x1FF);
                a->color = (uint8_t)(hw->sprite_ram[offs + 3] & 0x07u);
                a->flipx = (hw->sprite_ram[offs + 2] & 0x80u) ? 0x0Fu : 0x00u;
                a->flipy = (hw->sprite_ram[offs + 3] & 0x08u) ? 0x0Fu : 0x00u;
            }
        }

        uint8_t spr_line[POPEYE_FB_W];
        memset(spr_line, 0, sizeof(spr_line));

        for (int i = 0; i < 64; i++) {
            const PopeyeSprAttr *a = &attrs[i];
            if (a->color == 0u) {
                continue;
            }
            const uint8_t *src = v->sprites[a->code][a->row ^ a->flipy];
            const uint8_t base_pen = (uint8_t)(a->color * 4u);
            for (int x = 0; x < 16; x++) {
                int px = a->sx + x - 6;
                if ((unsigned)px < (unsigned)POPEYE_FB_W) {
                    if (flip) {
                        px ^= 0x1FF;
                    }
                    uint8_t p = src[x ^ a->flipx];
                    /* Note: transparent pixels intentionally overwrite earlier slots (matches MAME) */
                    spr_line[px] = p ? (uint8_t)(base_pen + p) : 0u;
                }
            }
        }

        for (int x = 0; x < POPEYE_FB_W; x++) {
            uint8_t sp = spr_line[x];
            if (sp != 0u) {
                fb_row[x] = spr_pal[sp];
            }
        }
    }

    /* Layer 3: Foreground 32x32 tilemap of 2x-scaled 8x8 1bpp chars (pen 0 transparent) */
    for (int ty = 2; ty < 30; ty++) {
        for (int tx = 0; tx < 32; tx++) {
            int map_tx = flip ? (31 - tx) : tx;
            int map_ty = flip ? (31 - ty) : ty;
            uint16_t idx = (uint16_t)(map_ty * 32 + map_tx);
            uint8_t code  = cpu->mem[0xA000u + idx];
            uint8_t color = (uint8_t)(cpu->mem[0xA400u + idx] & 0x0Fu);
            uint32_t fg = chr_pal[color];

            int dst_y0 = (ty - 2) * 16;
            int dst_x0 = tx * 16;
            for (int cy = 0; cy < 8; cy++) {
                int src_y = flip ? (7 - cy) : cy;
                const uint8_t *crow = v->chars[code][src_y];
                uint32_t *row0 = &v->fb[(dst_y0 + cy * 2) * POPEYE_FB_W + dst_x0];
                uint32_t *row1 = row0 + POPEYE_FB_W;
                for (int cx = 0; cx < 8; cx++) {
                    int src_x = flip ? (7 - cx) : cx;
                    if (crow[src_x]) {
                        row0[cx * 2]     = fg;
                        row0[cx * 2 + 1] = fg;
                        row1[cx * 2]     = fg;
                        row1[cx * 2 + 1] = fg;
                    }
                }
            }
        }
    }
}

int popeye_video_save_ppm(const PopeyeVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", POPEYE_FB_W, POPEYE_FB_H);
    uint8_t line[POPEYE_FB_W * 3];
    for (int y = 0; y < POPEYE_FB_H; y++) {
        const uint32_t *src = &v->fb[y * POPEYE_FB_W];
        for (int x = 0; x < POPEYE_FB_W; x++) {
            uint32_t c = src[x];
            line[x * 3 + 0] = (uint8_t)((c >> 16) & 0xFFu);
            line[x * 3 + 1] = (uint8_t)((c >> 8) & 0xFFu);
            line[x * 3 + 2] = (uint8_t)(c & 0xFFu);
        }
        fwrite(line, 1, sizeof(line), fp);
    }
    fclose(fp);
    return 1;
}

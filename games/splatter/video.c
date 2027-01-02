#include "video.h"

#include <string.h>

#define NS1_VIS_MIN_X 73
#define NS1_VIS_MAX_X 360
#define NS1_VIS_MIN_Y 16
#define NS1_VIS_MAX_Y 239
#define NS1_XEXTENT   (NS1_VIS_MIN_X + NS1_VIS_MAX_X + 1) /* 434 */
#define NS1_YEXTENT   (NS1_VIS_MIN_Y + NS1_VIS_MAX_Y + 1) /* 256 */

static inline int mod_pos(int v, int m) {
    int r = v % m;
    return (r < 0) ? (r + m) : r;
}

void splatter_video_init(SplatterVideo *v,
                         const uint8_t *tmap_chr,
                         const uint8_t *tmap_mask,
                         const uint8_t *sprite_rom) {
    memset(v, 0, sizeof(*v));
    v->tmap_chr   = tmap_chr;
    v->tmap_mask  = tmap_mask;
    v->sprite_rom = sprite_rom;
    splatter_video_reset(v);
}

void splatter_video_reset(SplatterVideo *v) {
    memset(v->pal_r, 0, sizeof(v->pal_r));
    memset(v->pal_g, 0, sizeof(v->pal_g));
    memset(v->pal_b, 0, sizeof(v->pal_b));
    memset(v->c116_regs, 0, sizeof(v->c116_regs));

    memset(v->vram, 0, sizeof(v->vram));
    memset(v->tmap_ctrl, 0, sizeof(v->tmap_ctrl));
    for (int i = 0; i < 6; i++) {
        v->tmap_pal_base[i] = 0x0800u;
        v->tmap_enable[i]   = 1u;
    }

    memset(v->spriteram, 0, sizeof(v->spriteram));
    v->copy_sprites = 0u;
    v->flip_screen  = 0u;

    memset(v->pen_buf, 0xFF, sizeof(v->pen_buf));
    memset(v->pri_buf, 0, sizeof(v->pri_buf));
    for (int i = 0; i < SPLATTER_FB_W * SPLATTER_FB_H; i++) {
        v->fb[i] = 0xFF000000u;
    }
}

uint8_t splatter_video_c116_r(const SplatterVideo *v, uint16_t off) {
    uint16_t idx = (uint16_t)(((off & 0x6000u) >> 2) | (off & 0x07FFu));
    switch (off & 0x1800u) {
        case 0x0000u: return v->pal_r[idx];
        case 0x0800u: return v->pal_g[idx];
        case 0x1000u: return v->pal_b[idx];
        default: {
            unsigned reg = (off & 0x0Fu) >> 1;
            return (off & 1u) ? (uint8_t)(v->c116_regs[reg] & 0xFFu)
                              : (uint8_t)(v->c116_regs[reg] >> 8);
        }
    }
}

void splatter_video_c116_w(SplatterVideo *v, uint16_t off, uint8_t val) {
    uint16_t idx = (uint16_t)(((off & 0x6000u) >> 2) | (off & 0x07FFu));
    switch (off & 0x1800u) {
        case 0x0000u: v->pal_r[idx] = val; return;
        case 0x0800u: v->pal_g[idx] = val; return;
        case 0x1000u: v->pal_b[idx] = val; return;
        default: {
            unsigned reg = (off & 0x0Fu) >> 1;
            if (off & 1u) {
                v->c116_regs[reg] = (uint16_t)((v->c116_regs[reg] & 0xFF00u) | val);
            } else {
                v->c116_regs[reg] = (uint16_t)((v->c116_regs[reg] & 0x00FFu) | ((uint16_t)val << 8));
            }
            return;
        }
    }
}

uint8_t splatter_video_c123_vram_r(const SplatterVideo *v, uint16_t off) {
    return v->vram[off & 0x7FFFu];
}

void splatter_video_c123_vram_w(SplatterVideo *v, uint16_t off, uint8_t val) {
    v->vram[off & 0x7FFFu] = val;
}

uint8_t splatter_video_c123_ctrl_r(const SplatterVideo *v, uint16_t off) {
    return v->tmap_ctrl[off & 0x1Fu];
}

void splatter_video_c123_ctrl_w(SplatterVideo *v, uint16_t off, uint8_t val) {
    off &= 0x1Fu;
    v->tmap_ctrl[off] = val;
    if (off >= 0x10u && off <= 0x15u) {
        v->tmap_enable[off & 7u] = (val & 0x08u) ? 0u : 1u;
    } else if (off >= 0x18u && off <= 0x1Du) {
        v->tmap_pal_base[off & 7u] = (uint16_t)(((uint16_t)(val & 0x07u) << 8) + 0x0800u);
    }
}

uint8_t splatter_video_spriteram_r(const SplatterVideo *v, uint16_t off) {
    return v->spriteram[off & 0x07FFu];
}

void splatter_video_spriteram_w(SplatterVideo *v, uint16_t off, uint8_t val) {
    off &= 0x07FFu;
    v->spriteram[off] = val;
    if (off == 0x07F2u) {
        v->copy_sprites = 1u;
    } else if (off == 0x07F6u) {
        v->flip_screen = (uint8_t)(val & 1u);
    }
}

void splatter_video_copy_sprites(SplatterVideo *v) {
    if (!v->copy_sprites) {
        return;
    }
    for (int i = 0; i < 0x800; i += 16) {
        memcpy(&v->spriteram[i + 10], &v->spriteram[i + 4], 6);
    }
    v->copy_sprites = 0u;
}

static void draw_tilemap_layer(SplatterVideo *v, int layer, uint8_t pri,
                               int min_x, int max_x, int min_y, int max_y) {
    static const int k_cols[6]      = { 64, 64, 64, 64, 36, 36 };
    static const int k_rows[6]      = { 64, 64, 64, 32, 28, 28 };
    static const uint32_t k_base[6] = { 0x0000u, 0x1000u, 0x2000u, 0x3000u, 0x3808u, 0x3C08u };
    static const int k_adj[4]       = { 4, 2, 1, 0 };

    const int cols  = k_cols[layer];
    const int rows  = k_rows[layer];
    const int map_w = cols * 8;
    const int map_h = rows * 8;
    const uint32_t base_word = k_base[layer];
    const uint16_t pal_base  = v->tmap_pal_base[layer];
    const int flip = v->flip_screen ? 1 : 0;

    int raw_sx = 0, raw_sy = 0;
    int m_dx, m_dy, m_dx_f, m_dy_f;
    if (layer < 4) {
        int off = layer * 4;
        raw_sx = ((int)v->tmap_ctrl[off + 0] << 8) | (int)v->tmap_ctrl[off + 1];
        raw_sy = ((int)v->tmap_ctrl[off + 2] << 8) | (int)v->tmap_ctrl[off + 3];
        int dx = 44 + k_adj[layer];
        m_dx   = NS1_VIS_MIN_X - dx;
        m_dy   = NS1_VIS_MIN_Y - 24;
        m_dx_f = NS1_VIS_MIN_X + SPLATTER_FB_W + dx;
        m_dy_f = NS1_VIS_MIN_Y + SPLATTER_FB_H + 24;
    } else {
        m_dx   = NS1_VIS_MIN_X;
        m_dy   = NS1_VIS_MIN_Y;
        m_dx_f = NS1_VIS_MIN_X;
        m_dy_f = NS1_VIS_MIN_Y;
    }

    int xpos, ypos;
    if (!flip) {
        xpos = m_dx - raw_sx;
        ypos = m_dy - raw_sy;
    } else {
        xpos = NS1_XEXTENT - map_w - (m_dx_f + raw_sx);
        ypos = NS1_YEXTENT - map_h - (m_dy_f + raw_sy);
    }

    for (int sy = min_y; sy <= max_y; sy++) {
        int ly = mod_pos(sy - ypos, map_h);
        int mem_y = flip ? ((map_h - 1) - ly) : ly;
        int row = mem_y >> 3;
        int py  = mem_y & 7;
        int row_word = (int)base_word + row * cols;
        int fb_row = (sy - NS1_VIS_MIN_Y) * SPLATTER_FB_W;

        for (int sx = min_x; sx <= max_x; sx++) {
            int lx = mod_pos(sx - xpos, map_w);
            int mem_x = flip ? ((map_w - 1) - lx) : lx;
            int col = mem_x >> 3;
            int px  = mem_x & 7;

            uint32_t widx = (uint32_t)(row_word + col);
            uint16_t code = (uint16_t)((((uint16_t)v->vram[widx * 2u] << 8) | v->vram[widx * 2u + 1u]) & 0x3FFFu);

            /* MAME tilemap.cpp:922: mask bit == 0 means transparent, 1 means opaque */
            uint32_t mask_off = (uint32_t)code * 8u + (uint32_t)py;
            if (mask_off >= SPLATTER_TMAP_MASK_SIZE) {
                continue;
            }
            if ((v->tmap_mask[mask_off] & (0x80u >> px)) == 0u) {
                continue;
            }

            uint32_t chr_off = (uint32_t)code * 64u + (uint32_t)py * 8u + (uint32_t)px;
            uint8_t pix = (chr_off < SPLATTER_TMAP_CHR_SIZE) ? v->tmap_chr[chr_off] : 0u;

            int out_idx = fb_row + (sx - NS1_VIS_MIN_X);
            v->pen_buf[out_idx] = (uint16_t)(pal_base + pix);
            v->pri_buf[out_idx] = pri;
        }
    }
}

static void draw_sprites(SplatterVideo *v, int min_x, int max_x, int min_y, int max_y) {
    static const int k_sprite_size[4] = { 16, 8, 32, 4 };
    const int xoffs = (int)v->spriteram[0x07F5] + (((int)v->spriteram[0x07F4] & 1) << 8);
    const int yoffs = (int)v->spriteram[0x07F7];
    const int global_flip = v->flip_screen ? 1 : 0;

    for (int off = 0x7E0; off >= 0; off -= 0x10) {
        const uint8_t *s = &v->spriteram[off];
        const uint8_t attr1    = s[10];
        const uint8_t attr2    = s[14];
        const uint8_t col_byte = s[12];

        int flipx = (attr1 >> 5) & 1;
        int flipy = attr2 & 1;
        const int sizex = k_sprite_size[(attr1 >> 6) & 3];
        const int sizey = k_sprite_size[(attr2 >> 1) & 3];
        const int tx = (int)(attr1 & 0x18u) & ~(sizex - 1);
        const int ty = (int)(attr2 & 0x18u) & ~(sizey - 1);

        int sx = (int)s[13] + (((int)col_byte & 1) << 8);
        int sy = -(int)s[15] - sizey;
        const uint32_t code = (uint32_t)s[11] | ((uint32_t)(attr1 & 7u) << 8);
        const uint8_t color = (uint8_t)(col_byte >> 1);
        const uint8_t spr_pri = (uint8_t)((attr2 >> 5) & 7u);

        sx += xoffs;
        sy -= yoffs;

        if (global_flip) {
            sx = -sx - sizex;
            sy = -sy - sizey;
            flipx ^= 1;
            flipy ^= 1;
        }

        sy++; /* hardware 1-scanline delay */
        sx = sx & 0x1FF;
        sy = ((sy + 16) & 0xFF) - 16;

        /* Quick reject against cliprect */
        if (sy + sizey - 1 < min_y || sy > max_y) {
            continue;
        }
        if (sx + sizex - 1 < min_x || sx > max_x) {
            continue;
        }

        const int is_shadow = (color == 0x7Fu);
        const uint32_t pmask = ((0xFFu << (spr_pri + 1u)) & 0xFFu) | (1u << 31);
        const uint32_t base_spr_off = code * 512u;
        if (base_spr_off + 512u > SPLATTER_SPRITE_SIZE) {
            continue;
        }

        for (int dy = 0; dy < sizey; dy++) {
            int py_scr = sy + dy;
            if (py_scr < min_y || py_scr > max_y) {
                continue;
            }
            int src_y = ty + (flipy ? (sizey - 1 - dy) : dy);
            int qy    = src_y & 15;
            int quad_row = (src_y >> 4) << 1;
            int fb_row = (py_scr - NS1_VIS_MIN_Y) * SPLATTER_FB_W;

            for (int dx = 0; dx < sizex; dx++) {
                int px_scr = sx + dx;
                if (px_scr < min_x || px_scr > max_x) {
                    continue;
                }
                int src_x = tx + (flipx ? (sizex - 1 - dx) : dx);
                int qx    = src_x & 15;
                int quad  = quad_row | (src_x >> 4);

                uint32_t boff = base_spr_off + (uint32_t)quad * 128u + (uint32_t)qy * 8u + (uint32_t)(qx >> 1);
                uint8_t b = v->sprite_rom[boff];
                uint8_t pix4 = (qx & 1) ? (b & 0x0Fu) : (b >> 4);
                if (pix4 == 0x0Fu) {
                    continue;
                }

                int out_idx = fb_row + (px_scr - NS1_VIS_MIN_X);
                uint8_t pridata = v->pri_buf[out_idx];

                if (is_shadow) {
                    /* MAME DRAWMODE_SHADOW: apply shadow once when bit 7 clear and priority passes;
                     * set bit 7 without setting pri=31 so normal sprites can still draw properly. */
                    if ((pridata & 0x80u) == 0u && (((1u << (pridata & 0x1Fu)) & pmask) == 0u)) {
                        uint16_t cur = v->pen_buf[out_idx];
                        if (cur >= 0x0800u && cur < 0x1000u) {
                            v->pen_buf[out_idx] = (uint16_t)(cur + 0x0800u);
                        }
                        v->pri_buf[out_idx] = (uint8_t)(pridata | 0x80u);
                    }
                } else {
                    /* MAME prio_transpen: pmask has bit 31 set, so an earlier (higher-offset / front)
                     * sprite that wrote pri=31 blocks later (lower-offset / back) sprites. */
                    if (((1u << (pridata & 0x1Fu)) & pmask) == 0u) {
                        v->pen_buf[out_idx] = (uint16_t)(((uint16_t)color << 4) | pix4);
                    }
                    v->pri_buf[out_idx] = 31u;
                }
            }
        }
    }
}

void splatter_video_render(SplatterVideo *v) {
    /* Background default: black */
    for (int i = 0; i < SPLATTER_FB_W * SPLATTER_FB_H; i++) {
        v->fb[i] = 0xFF000000u;
    }

    int min_x = NS1_VIS_MIN_X;
    int max_x = NS1_VIS_MAX_X;
    int min_y = NS1_VIS_MIN_Y;
    int max_y = NS1_VIS_MAX_Y;

    int r0 = (int)v->c116_regs[0] - 1;
    if (min_x < r0) min_x = r0;
    int r1 = (int)v->c116_regs[1] - 2;
    if (max_x > r1) max_x = r1;
    int r2 = (int)v->c116_regs[2] - 0x11;
    if (min_y < r2) min_y = r2;
    int r3 = (int)v->c116_regs[3] - 0x12;
    if (max_y > r3) max_y = r3;

    if (min_x > max_x || min_y > max_y) {
        return;
    }

    /* Clear clipped region of pen & priority buffers */
    for (int sy = min_y; sy <= max_y; sy++) {
        int fb_row = (sy - NS1_VIS_MIN_Y) * SPLATTER_FB_W;
        for (int sx = min_x; sx <= max_x; sx++) {
            int idx = fb_row + (sx - NS1_VIS_MIN_X);
            v->pen_buf[idx] = 0xFFFFu;
            v->pri_buf[idx] = 0u;
        }
    }

    /* Draw CUS123 tilemaps in priority order 0..7 */
    for (int pri = 0; pri < 8; pri++) {
        for (int layer = 0; layer < 6; layer++) {
            if (!v->tmap_enable[layer]) {
                continue;
            }
            if ((v->tmap_ctrl[0x10 + layer] & 0x07u) == (uint8_t)pri) {
                draw_tilemap_layer(v, layer, (uint8_t)pri, min_x, max_x, min_y, max_y);
            }
        }
    }

    /* Draw CUS39 sprites with priority & shadow against tilemaps */
    draw_sprites(v, min_x, max_x, min_y, max_y);

    /* Convert pens to ARGB32 with ROT180 screen rotation */
    for (int y = 0; y < SPLATTER_FB_H; y++) {
        int src_row = y * SPLATTER_FB_W;
        int dst_row = (SPLATTER_FB_H - 1 - y) * SPLATTER_FB_W;
        for (int x = 0; x < SPLATTER_FB_W; x++) {
            uint16_t pen = v->pen_buf[src_row + x];
            uint32_t col = 0xFF000000u;
            if (pen < 0x2000u) {
                col = 0xFF000000u
                    | ((uint32_t)v->pal_r[pen] << 16)
                    | ((uint32_t)v->pal_g[pen] << 8)
                    | (uint32_t)v->pal_b[pen];
            }
            v->fb[dst_row + (SPLATTER_FB_W - 1 - x)] = col;
        }
    }
}

void splatter_video_get_save(const SplatterVideo *v, SplatterVideoState *out) {
    memcpy(out->pal_r, v->pal_r, sizeof(out->pal_r));
    memcpy(out->pal_g, v->pal_g, sizeof(out->pal_g));
    memcpy(out->pal_b, v->pal_b, sizeof(out->pal_b));
    memcpy(out->c116_regs, v->c116_regs, sizeof(out->c116_regs));
    memcpy(out->vram, v->vram, sizeof(out->vram));
    memcpy(out->tmap_ctrl, v->tmap_ctrl, sizeof(out->tmap_ctrl));
    memcpy(out->tmap_pal_base, v->tmap_pal_base, sizeof(out->tmap_pal_base));
    memcpy(out->tmap_enable, v->tmap_enable, sizeof(out->tmap_enable));
    memcpy(out->spriteram, v->spriteram, sizeof(out->spriteram));
    out->copy_sprites = v->copy_sprites;
    out->flip_screen  = v->flip_screen;
}

void splatter_video_set_save(SplatterVideo *v, const SplatterVideoState *in) {
    memcpy(v->pal_r, in->pal_r, sizeof(v->pal_r));
    memcpy(v->pal_g, in->pal_g, sizeof(v->pal_g));
    memcpy(v->pal_b, in->pal_b, sizeof(v->pal_b));
    memcpy(v->c116_regs, in->c116_regs, sizeof(v->c116_regs));
    memcpy(v->vram, in->vram, sizeof(v->vram));
    memcpy(v->tmap_ctrl, in->tmap_ctrl, sizeof(v->tmap_ctrl));
    memcpy(v->tmap_pal_base, in->tmap_pal_base, sizeof(v->tmap_pal_base));
    memcpy(v->tmap_enable, in->tmap_enable, sizeof(v->tmap_enable));
    memcpy(v->spriteram, in->spriteram, sizeof(v->spriteram));
    v->copy_sprites = in->copy_sprites;
    v->flip_screen  = in->flip_screen;
}

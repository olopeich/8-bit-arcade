#include "video.h"

#include <stdio.h>
#include <string.h>

/* Clean-room Gun.Smoke video renderer (BSD-3-Clause).
 * Reference specification: MAME src/mame/capcom/gunsmoke.cpp.
 */

static inline uint8_t readbit(const uint8_t *src, uint32_t bitnum) {
    return (uint8_t)((src[bitnum >> 3] >> (7u - (bitnum & 7u))) & 1u);
}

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

static void decode_chars(GunsmokeVideo *v, const uint8_t *src) {
    /* MAME gunsmoke.cpp:490-498 charlayout (2-bpp 8x8, 1024 chars, reversed X/Y) */
    static const uint32_t planeoff[2] = { 4u, 0u };
    static const uint32_t xoff[8] = { 11u, 10u, 9u, 8u, 3u, 2u, 1u, 0u };
    static const uint32_t yoff[8] = {
        7u*16u, 6u*16u, 5u*16u, 4u*16u, 3u*16u, 2u*16u, 1u*16u, 0u*16u
    };

    for (uint32_t code = 0; code < 1024u; code++) {
        uint32_t base = code * (16u * 8u);
        for (uint32_t y = 0; y < 8u; y++) {
            uint32_t yo = yoff[y];
            for (uint32_t x = 0; x < 8u; x++) {
                uint8_t p = 0u;
                for (uint32_t pl = 0; pl < 2u; pl++) {
                    if (readbit(src, base + planeoff[pl] + yo + xoff[x])) {
                        p |= (uint8_t)(1u << (1u - pl));
                    }
                }
                v->chars[code][y][x] = p;
            }
        }
    }
}

static void decode_tiles_32x32(GunsmokeVideo *v, const uint8_t *src) {
    /* MAME gunsmoke.cpp:500-515 tilelayout (4-bpp 32x32, 512 tiles) */
    static const uint32_t planeoff[4] = {
        0x20000u * 8u + 4u, 0x20000u * 8u, 4u, 0u
    };
    static const uint32_t xoff[32] = {
        0u,       1u,       2u,       3u,       8u,       9u,       10u,      11u,
        64u*8u,   64u*8u+1u,  64u*8u+2u,  64u*8u+3u,  65u*8u,  65u*8u+1u,  65u*8u+2u,  65u*8u+3u,
        128u*8u,  128u*8u+1u, 128u*8u+2u, 128u*8u+3u, 129u*8u, 129u*8u+1u, 129u*8u+2u, 129u*8u+3u,
        192u*8u,  192u*8u+1u, 192u*8u+2u, 192u*8u+3u, 193u*8u, 193u*8u+1u, 193u*8u+2u, 193u*8u+3u
    };

    for (uint32_t code = 0; code < 512u; code++) {
        uint32_t base = code * (256u * 8u);
        for (uint32_t y = 0; y < 32u; y++) {
            uint32_t yoff = y * 16u;
            for (uint32_t x = 0; x < 32u; x++) {
                uint8_t p = 0u;
                for (uint32_t pl = 0; pl < 4u; pl++) {
                    if (readbit(src, base + planeoff[pl] + yoff + xoff[x])) {
                        p |= (uint8_t)(1u << (3u - pl));
                    }
                }
                v->tiles[code][y][x] = p;
            }
        }
    }
}

static void decode_sprites_16x16(GunsmokeVideo *v, const uint8_t *src) {
    /* MAME gunsmoke.cpp:517-527 spritelayout (4-bpp 16x16, 2048 sprites) */
    static const uint32_t planeoff[4] = {
        0x20000u * 8u + 4u, 0x20000u * 8u, 4u, 0u
    };
    static const uint32_t xoff[16] = {
        0u, 1u, 2u, 3u, 8u, 9u, 10u, 11u,
        32u*8u, 32u*8u+1u, 32u*8u+2u, 32u*8u+3u, 33u*8u, 33u*8u+1u, 33u*8u+2u, 33u*8u+3u
    };

    for (uint32_t code = 0; code < 2048u; code++) {
        uint32_t base = code * (64u * 8u);
        for (uint32_t y = 0; y < 16u; y++) {
            uint32_t yoff = y * 16u;
            for (uint32_t x = 0; x < 16u; x++) {
                uint8_t p = 0u;
                for (uint32_t pl = 0; pl < 4u; pl++) {
                    if (readbit(src, base + planeoff[pl] + yoff + xoff[x])) {
                        p |= (uint8_t)(1u << (3u - pl));
                    }
                }
                v->sprites[code][y][x] = p;
            }
        }
    }
}

int gunsmoke_video_load_roms(GunsmokeVideo *v, const char *rom_dir) {
    static uint8_t chars_rom[0x04000];
    static uint8_t tiles_rom[0x40000];
    static uint8_t spr_rom[0x40000];
    uint8_t prom_r[0x100], prom_g[0x100], prom_b[0x100];
    uint8_t prom_clut[0x100];
    uint8_t prom_tlut0[0x100], prom_tlut1[0x100];
    uint8_t prom_slut0[0x100], prom_slut1[0x100];

    memset(v, 0, sizeof(*v));

    if (!load_exact(rom_dir, "gs01.11f", chars_rom, sizeof(chars_rom))) return 0;
    if (!load_exact(rom_dir, "gs14.11c", v->bgtiles, sizeof(v->bgtiles))) return 0;

    if (!load_exact(rom_dir, "gs13.06c", &tiles_rom[0x00000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "gs12.05c", &tiles_rom[0x08000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "gs11.04c", &tiles_rom[0x10000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "gs10.02c", &tiles_rom[0x18000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "gs09.06a", &tiles_rom[0x20000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "gs08.05a", &tiles_rom[0x28000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "gs07.04a", &tiles_rom[0x30000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "gs06.02a", &tiles_rom[0x38000], 0x8000)) return 0;

    if (!load_exact(rom_dir, "gs22.06n", &spr_rom[0x00000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "gs21.04n", &spr_rom[0x08000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "gs20.03n", &spr_rom[0x10000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "gs19.01n", &spr_rom[0x18000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "gs18.06l", &spr_rom[0x20000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "gs17.04l", &spr_rom[0x28000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "gs16.03l", &spr_rom[0x30000], 0x8000)) return 0;
    if (!load_exact(rom_dir, "gs15.01l", &spr_rom[0x38000], 0x8000)) return 0;

    if (!load_exact(rom_dir, "g-01.03b", prom_r,     0x100)) return 0;
    if (!load_exact(rom_dir, "g-02.04b", prom_g,     0x100)) return 0;
    if (!load_exact(rom_dir, "g-03.05b", prom_b,     0x100)) return 0;
    if (!load_exact(rom_dir, "g-04.09d", prom_clut,  0x100)) return 0;
    if (!load_exact(rom_dir, "g-06.14a", prom_tlut0, 0x100)) return 0;
    if (!load_exact(rom_dir, "g-07.15a", prom_tlut1, 0x100)) return 0;
    if (!load_exact(rom_dir, "g-09.09f", prom_slut0, 0x100)) return 0;
    if (!load_exact(rom_dir, "g-08.08f", prom_slut1, 0x100)) return 0;

    /* Indirect 256-entry RGB palette (pal4bit) */
    for (int i = 0; i < 256; i++) {
        uint32_t r = prom_r[i] & 0x0Fu; r = (r << 4) | r;
        uint32_t g = prom_g[i] & 0x0Fu; g = (g << 4) | g;
        uint32_t b = prom_b[i] & 0x0Fu; b = (b << 4) | b;
        v->indirect[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }

    /* Chars use indirect colors 0x40..0x4F (0x4F = transparent) */
    for (int i = 0; i < 128; i++) {
        v->char_ctab[i] = (uint8_t)(prom_clut[i] | 0x40u);
    }

    /* Background tiles use indirect colors 0x00..0x3F */
    for (int i = 0; i < 256; i++) {
        v->tile_ctab[i] = (uint8_t)(prom_tlut0[i] | ((prom_tlut1[i] & 0x03u) << 4));
    }

    /* Sprites use indirect colors 0x80..0xFF */
    for (int i = 0; i < 256; i++) {
        v->spr_ctab[i] = (uint8_t)(prom_slut0[i] | ((prom_slut1[i] & 0x07u) << 4) | 0x80u);
    }

    decode_chars(v, chars_rom);
    decode_tiles_32x32(v, tiles_rom);
    decode_sprites_16x16(v, spr_rom);
    return 1;
}

void gunsmoke_video_render_frame(GunsmokeVideo *v, const Z80CPU *cpu, const GunsmokeHW *hw) {
    const uint8_t *fg_vram = &cpu->mem[0xD000];
    const uint8_t *fg_cram = &cpu->mem[0xD400];
    int flip = hw->flip_screen ? 1 : 0;

    int scrollx = (int)cpu->mem[0xD800] | ((int)cpu->mem[0xD801] << 8);
    int scrolly = (int)cpu->mem[0xD802];

    /* 1. Background tilemap (2048x8 of 32x32 4-bpp tiles in ROM gs14.11c, TILEMAP_SCAN_COLS) */
    if (hw->bgon) {
        for (int ny = 0; ny < GUNSMOKE_NATIVE_H; ny++) {
            int sy = 16 + ny;
            int ty_src = flip ? (255 - sy) : sy;
            int my = (ty_src + scrolly) & 255;
            int row = my >> 5;
            uint32_t *dst_row = &v->native_fb[ny * GUNSMOKE_NATIVE_W];

            for (int sx = 0; sx < GUNSMOKE_NATIVE_W; sx++) {
                int tx_src = flip ? (255 - sx) : sx;
                int mx = (tx_src + scrollx) & 65535;
                int col = (mx >> 5) & 2047;
                int tidx = (col << 3) | row;
                int offs = tidx << 1;
                uint8_t attr = v->bgtiles[offs + 1];
                int code = (int)v->bgtiles[offs] | (((int)attr & 0x01) << 8);
                int color = (attr & 0x3Cu) >> 2;
                /* TILE_FLIPYX((attr & 0xC0) >> 6): bit 0 = TILE_FLIPX, bit 1 = TILE_FLIPY */
                int px = mx & 31;
                int py = my & 31;
                if (attr & 0x40u) px = 31 - px;
                if (attr & 0x80u) py = 31 - py;
                uint8_t pix = v->tiles[code][py][px];
                dst_row[sx] = v->indirect[v->tile_ctab[(color << 4) | pix]];
            }
        }
    } else {
        for (int i = 0; i < GUNSMOKE_NATIVE_W * GUNSMOKE_NATIVE_H; i++) {
            v->native_fb[i] = 0xFF000000u;
        }
    }

    /* 2. Sprites from 4 KB buffered DMA (128 sprites spaced 32 bytes apart, transpen 0) */
    if (hw->objon) {
        const uint8_t *sr = hw->spr_buf;
        for (int offs = 0x1000 - 32; offs >= 0; offs -= 32) {
            int attr = sr[offs + 1];
            int bank = (attr & 0xC0) >> 6;
            int code = sr[offs];
            int color = attr & 0x0F;
            int flipx = 0;
            int flipy = (attr & 0x10) != 0;
            int sx0 = (int)sr[offs + 3] - ((attr & 0x20) << 3);
            int sy0 = (int)sr[offs + 2];

            if (bank == 3) {
                bank += hw->sprite3bank;
            }
            code += 256 * bank;
            code &= 2047;

            if (flip) {
                sx0 = 240 - sx0;
                sy0 = 240 - sy0;
                flipx = !flipx;
                flipy = !flipy;
            }

            int cbase = color << 4;
            for (int dy = 0; dy < 16; dy++) {
                int sy = sy0 + dy;
                if (sy < 16 || sy >= 240) {
                    continue;
                }
                int py = flipy ? (15 - dy) : dy;
                uint32_t *dst_row = &v->native_fb[(sy - 16) * GUNSMOKE_NATIVE_W];

                for (int dx = 0; dx < 16; dx++) {
                    int sx = sx0 + dx;
                    if (sx < 0 || sx >= GUNSMOKE_NATIVE_W) {
                        continue;
                    }
                    int px = flipx ? (15 - dx) : dx;
                    uint8_t pix = v->sprites[code][py][px];
                    if (pix != 0u) {
                        dst_row[sx] = v->indirect[v->spr_ctab[cbase | pix]];
                    }
                }
            }
        }
    }

    /* 3. Foreground text layer (32x32 8x8 chars, TILEMAP_SCAN_ROWS, transparent indirect pen 0x4F) */
    if (hw->chon) {
        for (int ny = 0; ny < GUNSMOKE_NATIVE_H; ny++) {
            int sy = 16 + ny;
            int ty_src = flip ? (255 - sy) : sy;
            int row = ty_src >> 3;
            uint32_t *dst_row = &v->native_fb[ny * GUNSMOKE_NATIVE_W];

            for (int sx = 0; sx < GUNSMOKE_NATIVE_W; sx++) {
                int tx_src = flip ? (255 - sx) : sx;
                int col = tx_src >> 3;
                int tidx = (row << 5) | col;
                uint8_t attr = fg_cram[tidx];
                int code = (int)fg_vram[tidx] + (((int)attr & 0xE0) << 2);
                int color = attr & 0x1F;
                int px = tx_src & 7;
                int py = ty_src & 7;
                uint8_t pix = v->chars[code][py][px];
                uint8_t ctab = v->char_ctab[(color << 2) | pix];
                if (ctab != 0x4Fu) {
                    dst_row[sx] = v->indirect[ctab];
                }
            }
        }
    }

    /* 4. Rotate native 256x224 -> vertical ROT270 224x256 */
    for (int ny = 0; ny < GUNSMOKE_NATIVE_H; ny++) {
        const uint32_t *src_row = &v->native_fb[ny * GUNSMOKE_NATIVE_W];
        int out_x = ny;
        for (int nx = 0; nx < GUNSMOKE_NATIVE_W; nx++) {
            int out_y = 255 - nx;
            v->fb[out_y * GUNSMOKE_FB_W + out_x] = src_row[nx];
        }
    }
}

int gunsmoke_video_save_ppm(const GunsmokeVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open PPM for write: %s\n", path);
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", GUNSMOKE_FB_W, GUNSMOKE_FB_H);
    uint8_t row[GUNSMOKE_FB_W * 3];
    for (int y = 0; y < GUNSMOKE_FB_H; y++) {
        const uint32_t *src = &v->fb[y * GUNSMOKE_FB_W];
        for (int x = 0; x < GUNSMOKE_FB_W; x++) {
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

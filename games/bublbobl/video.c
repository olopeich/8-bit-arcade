#include "video.h"

#include <stdio.h>
#include <stdlib.h>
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

int bublbobl_video_load_roms(BublboblVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));

    /* Allocate 512 KB gfx1 region filled with 0xFF before ROMREGION_INVERT */
    uint8_t *raw = (uint8_t *)malloc(0x80000);
    if (!raw) return 0;
    memset(raw, 0xFF, 0x80000);

    static const struct { const char *name; uint32_t off; } gfx_parts[12] = {
        { "a78-09.12", 0x00000 }, { "a78-10.13", 0x08000 },
        { "a78-11.14", 0x10000 }, { "a78-12.15", 0x18000 },
        { "a78-13.16", 0x20000 }, { "a78-14.17", 0x28000 },
        { "a78-15.30", 0x40000 }, { "a78-16.31", 0x48000 },
        { "a78-17.32", 0x50000 }, { "a78-18.33", 0x58000 },
        { "a78-19.34", 0x60000 }, { "a78-20.35", 0x68000 },
    };
    for (int i = 0; i < 12; i++) {
        if (!load_exact(rom_dir, gfx_parts[i].name, raw + gfx_parts[i].off, 0x8000)) {
            free(raw);
            return 0;
        }
    }
    if (!load_exact(rom_dir, "a71-25.41", v->prom, sizeof(v->prom))) {
        free(raw);
        return 0;
    }

    /* Apply ROMREGION_INVERT */
    for (uint32_t i = 0; i < 0x80000; i++) {
        raw[i] ^= 0xFFu;
    }

    /* Decode charlayout (8x8, 4bpp, RGN_FRAC(1,2)):
     *   planeoffsets = { 0, 4, 0x40000*8, 0x40000*8 + 4 }
     *   xoffsets     = { 3, 2, 1, 0, 11, 10, 9, 8 }
     *   yoffsets     = { 0*16, 1*16, ..., 7*16 }, charincrement = 16*8 (16 bytes)
     * Note: in MAME bit 0 is MSB of byte offset! So bitpos (b*8 + k) => (byte[b] >> (7 - k)) & 1.
     */
    const uint8_t *p0 = raw;
    const uint8_t *p1 = raw + 0x40000;
    for (uint32_t code = 0; code < BUBLBOBL_NUM_GFX; code++) {
        uint32_t base = code * 16u;
        uint8_t *dst = v->tiles[code];
        for (int y = 0; y < 8; y++) {
            uint8_t lo0 = p0[base + (uint32_t)y * 2u + 0u];
            uint8_t lo1 = p0[base + (uint32_t)y * 2u + 1u];
            uint8_t hi0 = p1[base + (uint32_t)y * 2u + 0u];
            uint8_t hi1 = p1[base + (uint32_t)y * 2u + 1u];
            for (int x = 0; x < 8; x++) {
                uint8_t bl = (x < 4) ? lo0 : lo1;
                uint8_t bh = (x < 4) ? hi0 : hi1;
                /* xoffset for x&3: 3,2,1,0 => MSB-first bit index = 7 - (3 - (x&3)) = 4 + (x&3)
                 * Plane 0 (bitpos 0..3 -> MSB bit3..0 of bl): wait check carefully:
                 * MAME xoffset {3,2,1,0} with planeoffset {0,4}:
                 *   plane 0 (MSBit = pen bit 3): bitpos 3,2,1,0 => (bl >> (7-3..7-0)) => (bl >> (4 + (x&3)))
                 *   plane 1 (pen bit 2):         bitpos 7,6,5,4 => (bl >> (0 + (x&3)))
                 *   plane 2 (pen bit 1):         bh bitpos 3..0 => (bh >> (4 + (x&3)))
                 *   plane 3 (LSBit = pen bit 0): bh bitpos 7..4 => (bh >> (0 + (x&3)))
                 */
                int sh = x & 3;
                uint8_t bit3 = (uint8_t)((bl >> (4 + sh)) & 1u);
                uint8_t bit2 = (uint8_t)((bl >> (0 + sh)) & 1u);
                uint8_t bit1 = (uint8_t)((bh >> (4 + sh)) & 1u);
                uint8_t bit0 = (uint8_t)((bh >> (0 + sh)) & 1u);
                dst[y * 8 + x] = (uint8_t)((bit3 << 3) | (bit2 << 2) | (bit1 << 1) | bit0);
            }
        }
    }

    free(raw);
    return 1;
}

static inline void draw_tile8(BublboblVideo *v, uint32_t code, uint32_t color,
                              int flipx, int flipy, int x, int y, const uint32_t *palette) {
    const uint8_t *tile = v->tiles[code & (BUBLBOBL_NUM_GFX - 1u)];
    uint32_t cbase = (color & 0x0Fu) << 4;

    for (int py = 0; py < 8; py++) {
        int dy = y + py;
        if (dy < 16 || dy > 239) continue;
        int sy = flipy ? (7 - py) : py;
        const uint8_t *src_row = tile + sy * 8;
        uint32_t *dst_row = &v->fb[(dy - 16) * BUBLBOBL_FB_W];
        for (int px = 0; px < 8; px++) {
            int dx = x + px;
            if (dx < 0 || dx >= BUBLBOBL_FB_W) continue;
            int sx = flipx ? (7 - px) : px;
            uint8_t pen = src_row[sx];
            if (pen == 15u) continue;
            dst_row[dx] = palette[cbase + pen];
        }
    }
}

void bublbobl_video_render_frame(BublboblVideo *v, const Z80CPU *main_cpu, const BublboblHW *hw) {
    /* Exact screen_update_bublbobl (MAME taito/bublbobl_v.cpp) */
    uint32_t bg = hw->palette[255];
    for (int i = 0; i < BUBLBOBL_FB_W * BUBLBOBL_FB_H; i++) {
        v->fb[i] = bg;
    }

    if (!hw->video_enable) {
        return;
    }

    const uint8_t *vram = &main_cpu->mem[0xC000];
    const uint8_t *obj  = &main_cpu->mem[0xDD00];
    const uint8_t *prom = v->prom;
    const int flip_scr  = hw->flip_screen ? 1 : 0;
    int sx = 0;

    for (int offs = 0; offs < 0x0300; offs += 4) {
        uint8_t b0 = obj[offs + 0];
        uint8_t b1 = obj[offs + 1];
        uint8_t b2 = obj[offs + 2];
        uint8_t b3 = obj[offs + 3];
        if ((b0 | b1 | b2 | b3) == 0u) continue;

        int gfx_num  = (int)b1;
        int gfx_attr = (int)b3;
        const uint8_t *prom_line = prom + 0x80 + ((gfx_num & 0xE0) >> 1);
        int gfx_offs = (gfx_num & 0x1F) * 0x80;
        if ((gfx_num & 0xA0) == 0xA0) gfx_offs |= 0x1000;

        int sy = -(int)b0;

        for (int yc = 0; yc < 32; yc++) {
            uint8_t pl = prom_line[yc >> 1];
            if (pl & 0x08u) continue; /* NEXT */
            if (!(pl & 0x04u)) {      /* next column */
                sx = (int)b2;
                if (gfx_attr & 0x40) sx -= 256;
            }

            for (int xc = 0; xc < 2; xc++) {
                int goffs = gfx_offs + xc * 0x40 + (yc & 7) * 0x02 + (int)(pl & 0x03u) * 0x10;
                uint8_t v0 = vram[goffs & 0x1FFF];
                uint8_t v1 = vram[(goffs + 1) & 0x1FFF];
                uint32_t code  = (uint32_t)v0 + 256u * (uint32_t)(v1 & 0x03u) + 1024u * (uint32_t)(gfx_attr & 0x0Fu);
                uint32_t color = (uint32_t)((v1 & 0x3Cu) >> 2);
                int fx = (v1 & 0x40u) ? 1 : 0;
                int fy = (v1 & 0x80u) ? 1 : 0;
                int x = sx + xc * 8;
                int y = (sy + yc * 8) & 0xFF;

                if (flip_scr) {
                    x = 248 - x;
                    y = 248 - y;
                    fx = !fx;
                    fy = !fy;
                }
                draw_tile8(v, code, color, fx, fy, x, y, hw->palette);
            }
        }
        sx += 16;
    }
}

int bublbobl_video_save_ppm(const BublboblVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return 0;
    fprintf(fp, "P6\n%d %d\n255\n", BUBLBOBL_FB_W, BUBLBOBL_FB_H);
    uint8_t row[BUBLBOBL_FB_W * 3];
    for (int y = 0; y < BUBLBOBL_FB_H; y++) {
        for (int x = 0; x < BUBLBOBL_FB_W; x++) {
            uint32_t p = v->fb[y * BUBLBOBL_FB_W + x];
            row[x * 3 + 0] = (uint8_t)((p >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((p >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(p & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

#include "video.h"

#include <stdio.h>
#include <string.h>

int atetris_video_load_roms(AtetrisVideo *v, const char *rom_dir) {
    uint8_t raw[0x10000];
    char path[512];
    snprintf(path, sizeof(path), "%s/136066-1101.35a", rom_dir);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open tile ROM: %s\n", path);
        return 0;
    }
    size_t got = fread(raw, 1, sizeof(raw), fp);
    fclose(fp);
    if (got != sizeof(raw)) {
        fprintf(stderr, "[ERROR] Unexpected size in %s: %zu != %zu\n", path, got, sizeof(raw));
        return 0;
    }

    /* MAME gfx_8x8x4_packed_msb: 2048 8x8 4-bpp tiles (32 bytes/tile, 4 bytes/row) */
    for (uint32_t t = 0; t < 2048u; t++) {
        const uint8_t *src = &raw[t * 32u];
        uint8_t *dst       = v->tiles[t];
        for (uint32_t y = 0; y < 8u; y++) {
            for (uint32_t px = 0; px < 4u; px++) {
                uint8_t b = src[y * 4u + px];
                dst[y * 8u + px * 2u + 0u] = (uint8_t)((b >> 4) & 0x0Fu);
                dst[y * 8u + px * 2u + 1u] = (uint8_t)(b & 0x0Fu);
            }
        }
    }
    memset(v->fb, 0, sizeof(v->fb));
    return 1;
}

void atetris_video_render(AtetrisVideo *v, const uint8_t *vram, const uint8_t *palram) {
    /* MAME palette_device::RGB_332: R=bits 7..5, G=bits 4..2, B=bits 1..0 */
    uint32_t pal[256];
    for (int i = 0; i < 256; i++) {
        uint8_t val = palram[i];
        uint8_t r3  = (uint8_t)((val >> 5) & 7u);
        uint8_t g3  = (uint8_t)((val >> 2) & 7u);
        uint8_t b2  = (uint8_t)(val & 3u);
        uint8_t r   = (uint8_t)((r3 << 5) | (r3 << 2) | (r3 >> 1));
        uint8_t g   = (uint8_t)((g3 << 5) | (g3 << 2) | (g3 >> 1));
        uint8_t b   = (uint8_t)((b2 << 6) | (b2 << 4) | (b2 << 2) | b2);
        pal[i] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }

    /* 64x32 tilemap (TILEMAP_SCAN_ROWS), visible 42x30 = 336x240 ROT0 */
    for (int ty = 0; ty < 30; ty++) {
        for (int tx = 0; tx < 42; tx++) {
            uint32_t idx  = (uint32_t)(ty * 64 + tx) * 2u;
            uint32_t code = (uint32_t)vram[idx] | ((uint32_t)(vram[idx + 1u] & 0x07u) << 8);
            uint32_t cbase = (uint32_t)(vram[idx + 1u] & 0xF0u);
            const uint8_t *tile = v->tiles[code];
            for (int py = 0; py < 8; py++) {
                uint32_t *row = &v->fb[(ty * 8 + py) * ATETRIS_FB_W + tx * 8];
                const uint8_t *ts = &tile[py * 8];
                for (int px = 0; px < 8; px++) {
                    row[px] = pal[cbase | ts[px]];
                }
            }
        }
    }
}

int atetris_video_save_ppm(const AtetrisVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return 0;
    fprintf(fp, "P6\n%d %d\n255\n", ATETRIS_FB_W, ATETRIS_FB_H);
    for (int i = 0; i < ATETRIS_FB_W * ATETRIS_FB_H; i++) {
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

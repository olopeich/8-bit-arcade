#ifndef DDRAGON2_VIDEO_H
#define DDRAGON2_VIDEO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DDRAGON2_FB_W 256
#define DDRAGON2_FB_H 240

typedef struct Ddragon2HW Ddragon2HW;

typedef struct Ddragon2Video {
    uint8_t  chars[2048][8][8];      /* 26a8-0e.19: 64 KB, 4-bpp */
    uint8_t  tiles[2048][16][16];    /* 26j4-0, 26j5-0: 256 KB, 4-bpp */
    uint8_t  sprites[6144][16][16];  /* 26j0..26a10: 768 KB, 4-bpp */
    uint32_t palette[512];           /* 0x00RRGGBB (xBGR_444) */
    uint32_t fb[DDRAGON2_FB_W * DDRAGON2_FB_H];
    int      frame_rendered;
} Ddragon2Video;

int  ddragon2_video_load_roms(Ddragon2Video *v, const char *rom_dir);
void ddragon2_video_update_palette(Ddragon2Video *v, uint16_t idx, uint8_t base, uint8_t ext);
void ddragon2_video_rebuild_palette(Ddragon2Video *v, const uint8_t *mem);
void ddragon2_video_render_scanline(Ddragon2Video *v, const uint8_t *mem, const Ddragon2HW *hw, int sy);
void ddragon2_video_render_full(Ddragon2Video *v, const uint8_t *mem, const Ddragon2HW *hw);
int  ddragon2_video_save_ppm(const Ddragon2Video *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* DDRAGON2_VIDEO_H */

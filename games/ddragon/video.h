#ifndef DDRAGON_VIDEO_H
#define DDRAGON_VIDEO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DDRAGON_FB_W 256
#define DDRAGON_FB_H 240

typedef struct DdragonHW DdragonHW;

typedef struct DdragonVideo {
    uint8_t  chars[1024][8][8];      /* 21j-5: 32 KB, 4-bpp */
    uint8_t  tiles[2048][16][16];    /* 21j-8,9,i,j: 256 KB, 4-bpp */
    uint8_t  sprites[4096][16][16];  /* 21j-a..h: 512 KB, 4-bpp */
    uint32_t palette[512];           /* 0x00RRGGBB (xBGR_444) */
    uint32_t fb[DDRAGON_FB_W * DDRAGON_FB_H];
    int      frame_rendered;
} DdragonVideo;

int  ddragon_video_load_roms(DdragonVideo *v, const char *rom_dir);
void ddragon_video_update_palette(DdragonVideo *v, uint16_t idx, uint8_t base, uint8_t ext);
void ddragon_video_rebuild_palette(DdragonVideo *v, const uint8_t *mem);
void ddragon_video_render_scanline(DdragonVideo *v, const uint8_t *mem, const DdragonHW *hw, int sy);
void ddragon_video_render_full(DdragonVideo *v, const uint8_t *mem, const DdragonHW *hw);
int  ddragon_video_save_ppm(const DdragonVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* DDRAGON_VIDEO_H */

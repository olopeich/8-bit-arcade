#ifndef GNG_VIDEO_H
#define GNG_VIDEO_H

#include <stdint.h>
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GNG_FB_W 256
#define GNG_FB_H 224
#define GNG_VIS_Y0 16 /* MAME screen.set_raw(..., 262, 16, 240) */

typedef struct {
    uint8_t  chars[1024][8][8];     /* 2bpp 8x8 foreground chars */
    uint8_t  tiles[1024][16][16];   /* 3bpp 16x16 background tiles */
    uint8_t  sprites[1024][16][16]; /* 4bpp 16x16 sprites */
    uint32_t palette[256];          /* 0x00RRGGBB live RAM palette */
    uint32_t fb[GNG_FB_W * GNG_FB_H];
} GngVideo;

int  gng_video_load_roms(GngVideo *v, const char *rom_dir);
void gng_video_render(GngVideo *v, const uint8_t *mem, const GngHW *hw);
int  gng_video_save_ppm(const GngVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* GNG_VIDEO_H */

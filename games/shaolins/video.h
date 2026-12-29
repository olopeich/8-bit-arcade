#ifndef SHAOLINS_VIDEO_H
#define SHAOLINS_VIDEO_H

#include <stdint.h>
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Shao-lin's Road video renderer (BSD-3-Clause).
 * Native visible area: 256x224 (gx in 0..255, gy in 16..239), ROT90 -> 224x256.
 */
#define SHAOLINS_FB_W 224
#define SHAOLINS_FB_H 256

typedef struct {
    uint8_t  tiles[512][8][8];          /* 4-bpp 8x8 BG/HUD tiles */
    uint8_t  sprites[256][16][16];      /* 4-bpp 16x16 sprites */
    uint32_t char_palette[8][16][16];   /* 8 banks x 16 colors x 16 pens */
    uint32_t spr_palette[8][16][16];
    uint8_t  spr_trans[16][16];         /* 1 when (spr_lut[col*16+pen] & 0x0F) == 0 */
    uint32_t fb[SHAOLINS_FB_W * SHAOLINS_FB_H];
} ShaolinsVideo;

int  shaolins_video_load_roms(ShaolinsVideo *v, const char *rom_dir);
void shaolins_video_render(ShaolinsVideo *v, const uint8_t *mem, const ShaolinsHW *hw);
int  shaolins_video_save_ppm(const ShaolinsVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* SHAOLINS_VIDEO_H */

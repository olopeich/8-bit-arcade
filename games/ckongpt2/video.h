#ifndef CKONG_VIDEO_H
#define CKONG_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CKONG_NATIVE_W 256
#define CKONG_NATIVE_H 224
#define CKONG_VIS_Y0   16
#define CKONG_VIS_Y1   240 /* exclusive (scanlines 16..239) */

/* Rotated ROT270 vertical monitor framebuffer */
#define CKONG_FB_W 224
#define CKONG_FB_H 256

typedef struct {
    uint8_t  tiles[1024][8][8];      /* 2 bpp characters (from tile ROM) */
    uint8_t  sprites[256][16][16];   /* 2 bpp 16x16 sprites (from tile ROM) */
    uint8_t  bs_tiles[256][8][8];    /* 2 bpp 8x8 bigsprite tiles */
    uint32_t palette[96];            /* 16*4 + 8*4 entries (0xFFRRGGBB) */

    uint8_t  native_idx[256 * 256];
    uint32_t fb[CKONG_FB_W * CKONG_FB_H];
} CkongVideo;

int  ckong_video_load_roms(CkongVideo *v, const char *rom_dir);
void ckong_video_render_frame(CkongVideo *v, const Z80CPU *cpu, const CkongHW *hw);
int  ckong_video_save_ppm(const CkongVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* CKONG_VIDEO_H */

#ifndef BOMBJACK_VIDEO_H
#define BOMBJACK_VIDEO_H

#include <stdint.h>

#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Native: 256x256 (visible y=16..239 -> 256x224), ROT90 -> portrait 224x256 */
#define BOMBJACK_NATIVE_W 256
#define BOMBJACK_NATIVE_H 256
#define BOMBJACK_VIS_Y0   16
#define BOMBJACK_VIS_H    224
#define BOMBJACK_FB_W     224
#define BOMBJACK_FB_H     256

struct BombjackHW;

typedef struct BombjackVideo {
    uint8_t  fg_tiles[512][64];    /* 8x8 3-bpp foreground tiles */
    uint8_t  bg_tiles[256][256];   /* 16x16 3-bpp background tiles */
    uint8_t  spr16[256][256];      /* 16x16 3-bpp sprites */
    uint8_t  spr32[64][1024];      /* 32x32 3-bpp large sprites */
    uint8_t  bgmaps[0x2000];       /* 02_p04t.bin reloaded at 0x1000 */
    uint32_t pal[128];             /* Decoded xBGR_444 -> 0x00RRGGBB */
    uint32_t native_fb[BOMBJACK_NATIVE_W * BOMBJACK_NATIVE_H];
    uint32_t fb[BOMBJACK_FB_W * BOMBJACK_FB_H];
} BombjackVideo;

int  bombjack_video_load_roms(BombjackVideo *v, const char *rom_dir);
void bombjack_video_render(BombjackVideo *v, const Z80CPU *cpu, const struct BombjackHW *hw);
int  bombjack_video_save_ppm(const BombjackVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* BOMBJACK_VIDEO_H */

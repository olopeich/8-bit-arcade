#ifndef BLKTIGER_VIDEO_H
#define BLKTIGER_VIDEO_H

#include <stdint.h>

#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Black Tiger visible resolution (ROT0, 256x224, y=16..239) */
#define BLKTIGER_FB_W 256
#define BLKTIGER_FB_H 224

typedef struct {
    /* Pre-decoded planar graphics */
    uint8_t  chars[2048][8][8];     /* 2-bpp 8x8 foreground text */
    uint8_t  tiles[2048][16][16];   /* 4-bpp 16x16 background tiles */
    uint8_t  sprites[2048][16][16]; /* 4-bpp 16x16 sprites */

    /* Dynamic 1024-entry xBRG_444 palette (0xD800..0xDFFF) */
    uint32_t palette[1024];

    /* Output ARGB32 framebuffer */
    uint32_t fb[BLKTIGER_FB_W * BLKTIGER_FB_H];
} BlktigerVideo;

int  blktiger_video_load_roms(BlktigerVideo *v, const char *rom_dir);
void blktiger_video_render_frame(BlktigerVideo *v, const Z80CPU *cpu, const BlktigerHW *hw);
int  blktiger_video_save_ppm(const BlktigerVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* BLKTIGER_VIDEO_H */

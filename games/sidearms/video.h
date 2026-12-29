#ifndef SIDEARMS_VIDEO_H
#define SIDEARMS_VIDEO_H

#include <stdint.h>

#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Hyper Dyne Side Arms visible resolution (ROT0, 384x224, x=64..447, y=16..239) */
#define SIDEARMS_FB_W 384
#define SIDEARMS_FB_H 224

typedef struct {
    /* Pre-decoded planar graphics */
    uint8_t  chars[1024][8][8];     /* 2-bpp 8x8 foreground text (a_10j.rom) */
    uint8_t  tiles[512][32][32];    /* 4-bpp 32x32 background tiles */
    uint8_t  sprites[2048][16][16]; /* 4-bpp 16x16 sprites */

    /* Raw tilemap and starfield ROMs */
    uint8_t  bgtiles2[0x8000];      /* b_03d.rom */
    uint8_t  starfield[0x8000];     /* b_11j.rom */

    /* Dynamic 1024-entry xBRG_444 palette (0xC000..0xC7FF) */
    uint32_t palette[1024];

    /* Output ARGB32 framebuffer */
    uint32_t fb[SIDEARMS_FB_W * SIDEARMS_FB_H];
} SidearmsVideo;

int  sidearms_video_load_roms(SidearmsVideo *v, const char *rom_dir);
void sidearms_video_render_frame(SidearmsVideo *v, const Z80CPU *cpu, const SidearmsHW *hw);
int  sidearms_video_save_ppm(const SidearmsVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* SIDEARMS_VIDEO_H */

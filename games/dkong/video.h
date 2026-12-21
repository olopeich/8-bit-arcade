#ifndef DKONG_VIDEO_H
#define DKONG_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DKONG_NATIVE_W 256
#define DKONG_NATIVE_H 224
#define DKONG_VIS_Y0   16
#define DKONG_VIS_Y1   240 /* exclusive (scanlines 16..239) */

/* Rotated ROT270 vertical monitor framebuffer */
#define DKONG_FB_W 224
#define DKONG_FB_H 256

typedef struct {
    uint8_t  tiles[256][8][8];      /* 2 bpp planar tiles (0..3) */
    uint8_t  sprites[128][16][16];  /* 2 bpp sprites (0..3, 0=transparent) */
    uint32_t palette[256];          /* 0xFFRRGGBB */
    uint8_t  color_codes[256];      /* v-5e.bpr per-column/4-row tile colors */

    uint32_t native_fb[DKONG_NATIVE_W * DKONG_NATIVE_H];
    uint32_t fb[DKONG_FB_W * DKONG_FB_H];
} DkongVideo;

int  dkong_video_load_roms(DkongVideo *v, const char *rom_dir);
void dkong_video_init(DkongVideo *v, const uint8_t *gfx1, const uint8_t *gfx2, const uint8_t *proms);
void dkong_video_render_frame(DkongVideo *v, const Z80CPU *cpu, const DkongHW *hw);
int  dkong_video_save_ppm(const DkongVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* DKONG_VIDEO_H */

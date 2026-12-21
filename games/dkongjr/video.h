#ifndef DKJR_VIDEO_H
#define DKJR_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DKJR_NATIVE_W 256
#define DKJR_NATIVE_H 224
#define DKJR_VIS_Y0   16
#define DKJR_VIS_Y1   240 /* exclusive (scanlines 16..239) */

/* Rotated ROT270 vertical monitor framebuffer */
#define DKJR_FB_W 224
#define DKJR_FB_H 256

typedef struct {
    uint8_t  tiles[512][8][8];      /* 512 2 bpp planar tiles (2 banks of 256) */
    uint8_t  sprites[128][16][16];  /* 2 bpp sprites (0..3, 0=transparent) */
    uint32_t palette[256];          /* 0xFFRRGGBB */
    uint8_t  color_codes[256];      /* djr1-v-2n.2n per-column/4-row tile colors */

    uint32_t native_fb[DKJR_NATIVE_W * DKJR_NATIVE_H];
    uint32_t fb[DKJR_FB_W * DKJR_FB_H];
} DkjrVideo;

int  dkjr_video_load_roms(DkjrVideo *v, const char *rom_dir);
void dkjr_video_init(DkjrVideo *v, const uint8_t *gfx1, const uint8_t *gfx2, const uint8_t *proms);
void dkjr_video_render_frame(DkjrVideo *v, const Z80CPU *cpu, const DkjrHW *hw);
int  dkjr_video_save_ppm(const DkjrVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* DKJR_VIDEO_H */

#ifndef XSLEENA_VIDEO_H
#define XSLEENA_VIDEO_H

#include <stdint.h>
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define XSLEENA_FB_W   256
#define XSLEENA_FB_H   240
#define XSLEENA_VIS_Y0 8

typedef struct XsleenaVideo {
    uint8_t  chars[1024][8][8];       /* gfx1: 8x8 4bpp */
    uint8_t  bg1_tiles[2048][16][16]; /* gfx2: 16x16 4bpp (bgram[1], pal base 256) */
    uint8_t  bg0_tiles[2048][16][16]; /* gfx3: 16x16 4bpp (bgram[0], pal base 384) */
    uint8_t  sprites[2048][16][16];   /* gfx4: 16x16 4bpp (spriteram, pal base 128) */
    uint32_t palette[512];            /* 0x00RRGGBB decoded from xBGR_444 */
    uint32_t fb[XSLEENA_FB_W * XSLEENA_FB_H];
} XsleenaVideo;

int  xsleena_video_load_roms(XsleenaVideo *v, const char *rom_dir);
void xsleena_video_update_palette(XsleenaVideo *v, uint16_t idx, uint8_t base, uint8_t ext);
void xsleena_video_rebuild_palette(XsleenaVideo *v, const XsleenaHW *hw);
void xsleena_video_render_scanline(XsleenaVideo *v, const uint8_t *mem, const XsleenaHW *hw, int raw_y);
void xsleena_video_render_full(XsleenaVideo *v, const uint8_t *mem, const XsleenaHW *hw);
int  xsleena_video_save_ppm(const XsleenaVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* XSLEENA_VIDEO_H */

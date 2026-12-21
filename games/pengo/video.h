#ifndef PENGO_VIDEO_H
#define PENGO_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PENGO_NATIVE_W 288 /* 36 cols x 8 px */
#define PENGO_NATIVE_H 224 /* 28 rows x 8 px */

/* Rotated ROT90 vertical portrait framebuffer */
#define PENGO_FB_W 224
#define PENGO_FB_H 288

typedef struct {
    uint8_t  tiles[512][8][8];     /* 2 bpp (0..3), 2 banks of 256 */
    uint8_t  sprites[128][16][16]; /* 2 bpp (0..3), 2 banks of 64 */
    uint32_t palette[32];          /* 0xFFRRGGBB (2 banks of 16) */
    uint8_t  clut[256];            /* pr1634.ic88 first 256 entries (& 0x0F) */

    uint32_t native_fb[PENGO_NATIVE_W * PENGO_NATIVE_H];
    uint32_t fb[PENGO_FB_W * PENGO_FB_H];
} PengoVideo;

int  pengo_video_load_roms(PengoVideo *v, const char *rom_dir);
void pengo_video_init(PengoVideo *v, const uint8_t *gfx1, const uint8_t *proms);
void pengo_video_render_frame(PengoVideo *v, const Z80CPU *cpu, const PengoHW *hw);
int  pengo_video_save_ppm(const PengoVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* PENGO_VIDEO_H */

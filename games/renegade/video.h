#ifndef RENEGADE_VIDEO_H
#define RENEGADE_VIDEO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Renegade (Technos Japan 1986) video renderer (BSD-3-Clause).
 * Reference specification: MAME src/mame/technos/renegade.cpp.
 * Visible screen: 256x238 (lines 19..256 of 272), ROT0.
 */

#define RENEGADE_FB_W 256
#define RENEGADE_FB_H 238

typedef struct {
    uint8_t  chars[1024 * 64];   /* 1024 x 8x8 decoded 3-bpp pixels (0..7) */
    uint8_t  tiles[2048 * 256];  /* 8 banks x 256 x 16x16 decoded 3-bpp pixels */
    uint8_t  sprites[4096 * 256];/* 16 banks x 256 x 16x16 decoded 3-bpp pixels */
    uint32_t fb[RENEGADE_FB_W * RENEGADE_FB_H];
} RenegadeVideo;

int             renegade_video_load_roms(RenegadeVideo *v, const char *rom_dir);
void            renegade_video_render(RenegadeVideo *v, const uint8_t *mem,
                                      uint16_t scrollx, uint8_t flip_screen);
const uint32_t *renegade_video_framebuffer(const RenegadeVideo *v);
int             renegade_video_save_ppm(const RenegadeVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* RENEGADE_VIDEO_H */

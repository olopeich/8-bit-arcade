#ifndef GALAXIAN_VIDEO_H
#define GALAXIAN_VIDEO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Galaxian video renderer with 17-bit LFSR starfield (BSD-3-Clause).
 * Reference specification: MAME src/mame/galaxian/galaxian_v.cpp.
 * Native visible area: 256x224 (gx in 0..255, gy in 16..239), ROT90 -> 224x256.
 */

#define GALAXIAN_FB_W        224
#define GALAXIAN_FB_H        256
#define GALAXIAN_STAR_PERIOD 131071u

typedef struct {
    uint8_t  gfx1[0x1000];      /* 1h.bin + 1k.bin */
    uint8_t  prom[0x0020];      /* 6l.bpr */
    uint32_t palette[32];
    uint32_t star_color[64];
    uint8_t  stars[GALAXIAN_STAR_PERIOD];
    uint32_t star_origin;
    uint32_t fb[GALAXIAN_FB_W * GALAXIAN_FB_H];
} GalaxianVideo;

int             galaxian_video_load_roms(GalaxianVideo *v, const char *rom_dir);
void            galaxian_video_reset(GalaxianVideo *v);
void            galaxian_video_advance_stars(GalaxianVideo *v, uint8_t flip_x);
void            galaxian_video_render(GalaxianVideo *v, const uint8_t *mem,
                                      uint8_t stars_en, uint8_t flip_x, uint8_t flip_y);
const uint32_t *galaxian_video_framebuffer(const GalaxianVideo *v);
int             galaxian_video_save_ppm(const GalaxianVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* GALAXIAN_VIDEO_H */

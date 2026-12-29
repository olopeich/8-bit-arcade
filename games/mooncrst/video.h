#ifndef MOONCRST_VIDEO_H
#define MOONCRST_VIDEO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Moon Cresta video renderer with 17-bit LFSR starfield and gfxbank (BSD-3-Clause).
 * Reference specification: MAME src/mame/galaxian/galaxian_v.cpp.
 * Native visible area: 256x224 (gx in 0..255, gy in 16..239), ROT90 -> 224x256.
 */

#define MOONCRST_FB_W        224
#define MOONCRST_FB_H        256
#define MOONCRST_STAR_PERIOD 131071u

typedef struct {
    uint8_t  gfx1[0x2000];      /* mcs_b, mcs_d (plane 0) + mcs_a, mcs_c (plane 1) */
    uint8_t  prom[0x0020];      /* l06_prom.bin */
    uint32_t palette[32];
    uint32_t star_color[64];
    uint8_t  stars[MOONCRST_STAR_PERIOD];
    uint32_t star_origin;
    uint32_t fb[MOONCRST_FB_W * MOONCRST_FB_H];
} MooncrstVideo;

int             mooncrst_video_load_roms(MooncrstVideo *v, const char *rom_dir);
void            mooncrst_video_reset(MooncrstVideo *v);
void            mooncrst_video_advance_stars(MooncrstVideo *v, uint8_t flip_x);
void            mooncrst_video_render(MooncrstVideo *v, const uint8_t *mem,
                                      const uint8_t gfxbank[3],
                                      uint8_t stars_en, uint8_t flip_x, uint8_t flip_y);
const uint32_t *mooncrst_video_framebuffer(const MooncrstVideo *v);
int             mooncrst_video_save_ppm(const MooncrstVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* MOONCRST_VIDEO_H */

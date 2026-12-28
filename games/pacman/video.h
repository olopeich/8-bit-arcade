#ifndef PACMAN_VIDEO_H
#define PACMAN_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PACMAN_NATIVE_W 288 /* 36 cols x 8 px */
#define PACMAN_NATIVE_H 224 /* 28 rows x 8 px */

/* Rotated ROT90 vertical portrait framebuffer */
#define PACMAN_FB_W 224
#define PACMAN_FB_H 288

typedef struct {
    uint8_t  tiles[256][8][8];    /* 2 bpp (0..3) from pacman.5e */
    uint8_t  sprites[64][16][16]; /* 2 bpp (0..3) from pacman.5f */
    uint32_t palette[32];         /* 0xFFRRGGBB from 82s123.7f */
    uint8_t  clut[256];           /* 82s126.4a (& 0x0F) */

    uint32_t native_fb[PACMAN_NATIVE_W * PACMAN_NATIVE_H];
    uint32_t fb[PACMAN_FB_W * PACMAN_FB_H];
} PacmanVideo;

int  pacman_video_load_roms(PacmanVideo *v, const char *rom_dir);
void pacman_video_init(PacmanVideo *v, const uint8_t *gfx1, const uint8_t *proms);
void pacman_video_render_frame(PacmanVideo *v, const Z80CPU *cpu, const PacmanHW *hw);
int  pacman_video_save_ppm(const PacmanVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* PACMAN_VIDEO_H */

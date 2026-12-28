#ifndef SHOOTOUT_VIDEO_H
#define SHOOTOUT_VIDEO_H

#include <stdint.h>

#include "m6502rt.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SHOOTOUT_FB_W 256
#define SHOOTOUT_FB_H 240

typedef struct ShootoutVideo {
    uint8_t  chars[1024][64];                    /* 1024 8x8 2-bpp foreground/text tiles */
    uint8_t  tiles[2048][64];                    /* 2048 8x8 2-bpp background tiles */
    uint8_t  sprites[2048][256];                 /* 2048 16x16 3-bpp sprites */
    uint32_t palette_rgb[256];                   /* gb08.k10 BBGGGRRR 0x00RRGGBB */
    uint8_t  canvas[256][256];                   /* Unrotated 256x256 palette-index canvas */
    uint8_t  prio[256][256];                     /* Foreground priority mask (1 where fg opaque) */
    uint32_t fb[SHOOTOUT_FB_W * SHOOTOUT_FB_H];  /* Final ROT180 256x240 0x00RRGGBB output */
} ShootoutVideo;

int  shootout_video_load_roms(ShootoutVideo *v, const char *rom_dir);
void shootout_video_render(ShootoutVideo *v, const M6502CPU *cpu, int flip_screen, uint64_t frame_num);
int  shootout_video_save_ppm(const ShootoutVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* SHOOTOUT_VIDEO_H */

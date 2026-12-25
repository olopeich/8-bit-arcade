#ifndef MIKIE_VIDEO_H
#define MIKIE_VIDEO_H

#include <stdint.h>
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Native 256x224 rotated ROT270 -> 224x256 vertical display */
#define MIKIE_NATIVE_W 256
#define MIKIE_NATIVE_H 224
#define MIKIE_FB_W     224
#define MIKIE_FB_H     256

typedef struct {
    uint8_t  tiles[512][8][8];
    uint8_t  sprites[2][256][16][16];
    uint32_t char_palette[8][16][16];
    uint32_t spr_palette[8][16][16];
    uint32_t native_fb[MIKIE_NATIVE_W * MIKIE_NATIVE_H];
    uint32_t fb[MIKIE_FB_W * MIKIE_FB_H];
} MikieVideo;

int  mikie_video_load_roms(MikieVideo *v, const char *rom_dir);
void mikie_video_render(MikieVideo *v, const uint8_t *mem, const MikieHW *hw);
int  mikie_video_save_ppm(const MikieVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* MIKIE_VIDEO_H */

#ifndef IRONHORS_VIDEO_H
#define IRONHORS_VIDEO_H

#include <stdint.h>
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define IRONHORS_FB_W 240
#define IRONHORS_FB_H 224

typedef struct {
    uint8_t  tiles[4096][8][8];      /* 4096 8x8 4bpp tiles (gfx_8x8x4_packed_msb) */
    uint32_t char_palette[8][16][16];
    uint32_t spr_palette[8][16][16];
    uint32_t fb[IRONHORS_FB_W * IRONHORS_FB_H];
} IronhorsVideo;

int  ironhors_video_load_roms(IronhorsVideo *v, const char *rom_dir);
void ironhors_video_render(IronhorsVideo *v, const uint8_t *mem, const IronhorsHW *hw);
int  ironhors_video_save_ppm(const IronhorsVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* IRONHORS_VIDEO_H */

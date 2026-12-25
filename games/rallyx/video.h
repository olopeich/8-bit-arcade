#ifndef RALLYX_VIDEO_H
#define RALLYX_VIDEO_H

#include <stdint.h>
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Horizontal ROT0 display: 36x8 x 28x8 = 288x224 */
#define RALLYX_FB_W 288
#define RALLYX_FB_H 224

typedef struct {
    uint8_t  tiles[256][8][8];
    uint8_t  sprites[64][16][16];
    uint8_t  dots[8][4][4];
    uint8_t  color_lut[256];
    uint32_t palette[32];
    uint8_t  idx_fb[RALLYX_FB_W * RALLYX_FB_H];
    uint8_t  prio_fb[RALLYX_FB_W * RALLYX_FB_H];
    uint32_t fb[RALLYX_FB_W * RALLYX_FB_H];
} RallyxVideo;

int  rallyx_video_load_roms(RallyxVideo *v, const char *rom_dir);
void rallyx_video_render(RallyxVideo *v, const uint8_t *mem, const RallyxHW *hw);
int  rallyx_video_save_ppm(const RallyxVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* RALLYX_VIDEO_H */

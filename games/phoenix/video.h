#ifndef PHOENIX_VIDEO_H
#define PHOENIX_VIDEO_H

#include <stdint.h>
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Native 256x208 rotated ROT90 -> vertical 208x256 */
#define PHOENIX_NATIVE_W 256
#define PHOENIX_NATIVE_H 208
#define PHOENIX_FB_W     208
#define PHOENIX_FB_H     256

typedef struct {
    uint8_t  bgtiles[256][8][8];
    uint8_t  fgtiles[256][8][8];
    uint32_t palette[256];
    uint32_t fb[PHOENIX_FB_W * PHOENIX_FB_H];
} PhoenixVideo;

int  phoenix_video_load_roms(PhoenixVideo *v, const char *rom_dir);
void phoenix_video_render(PhoenixVideo *v, const uint8_t *mem, const PhoenixHW *hw);
int  phoenix_video_save_ppm(const PhoenixVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* PHOENIX_VIDEO_H */

#ifndef ATETRIS_VIDEO_H
#define ATETRIS_VIDEO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ATETRIS_FB_W 336
#define ATETRIS_FB_H 240

typedef struct {
    uint8_t  tiles[2048][64];
    uint32_t fb[ATETRIS_FB_W * ATETRIS_FB_H];
} AtetrisVideo;

int  atetris_video_load_roms(AtetrisVideo *v, const char *rom_dir);
void atetris_video_render(AtetrisVideo *v, const uint8_t *vram, const uint8_t *palram);
int  atetris_video_save_ppm(const AtetrisVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* ATETRIS_VIDEO_H */

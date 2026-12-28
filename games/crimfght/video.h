#ifndef CRIMFGHT_VIDEO_H
#define CRIMFGHT_VIDEO_H

#include <stdint.h>

#include "k052109.h"
#include "k051960.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CRIMFGHT_FB_W 320
#define CRIMFGHT_FB_H 224

typedef struct {
    K052109  k052109;
    K051960  k051960;
    uint32_t pal_rgb[512];
    uint8_t  prio_buf[CRIMFGHT_FB_W * CRIMFGHT_FB_H];
    uint32_t fb[CRIMFGHT_FB_W * CRIMFGHT_FB_H];
} CrimfghtVideo;

int  crimfght_video_load_roms(CrimfghtVideo *v, const char *rom_dir);
void crimfght_video_reset(CrimfghtVideo *v);
void crimfght_video_render(CrimfghtVideo *v, const uint8_t *palram);
int  crimfght_video_save_ppm(const CrimfghtVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* CRIMFGHT_VIDEO_H */

#ifndef AMIDAR_VIDEO_H
#define AMIDAR_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AMIDAR_FB_W 224
#define AMIDAR_FB_H 256

typedef struct {
    uint8_t  gfx1[0x1000];  /* 2 KB plane 0 (5f) + 2 KB plane 1 (5h) */
    uint8_t  prom[0x0020];  /* amidar.clr */
    uint32_t palette[32];
    uint32_t fb[AMIDAR_FB_W * AMIDAR_FB_H];
} AmidarVideo;

int  amidar_video_load_roms(AmidarVideo *v, const char *rom_dir);
void amidar_video_render_frame(AmidarVideo *v, const Z80CPU *cpu, const AmidarHW *hw);
int  amidar_video_save_ppm(const AmidarVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* AMIDAR_VIDEO_H */

#ifndef POPEYE_VIDEO_H
#define POPEYE_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define POPEYE_FB_W 512
#define POPEYE_FB_H 448

typedef struct {
    uint8_t  chars[256][8][8];      /* 256 8x8 1bpp chars (scaled 2x to 16x16) */
    uint8_t  sprites[512][16][16];  /* 512 16x16 2bpp sprites */

    uint8_t  prom_bg[32];
    uint8_t  prom_char[32];
    uint8_t  prom_spr[256];

    uint32_t pal_bg[2][16];
    uint32_t pal_char[2][16];
    uint32_t pal_spr[8][32];

    uint32_t fb[POPEYE_FB_W * POPEYE_FB_H];
} PopeyeVideo;

int  popeye_video_load_roms(PopeyeVideo *v, const char *rom_dir);
void popeye_video_render_frame(PopeyeVideo *v, const Z80CPU *cpu, const PopeyeHW *hw);
int  popeye_video_save_ppm(const PopeyeVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* POPEYE_VIDEO_H */

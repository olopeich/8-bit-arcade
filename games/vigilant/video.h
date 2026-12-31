#ifndef VIGILANT_VIDEO_H
#define VIGILANT_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define VIGILANT_FB_W 256
#define VIGILANT_FB_H 256

typedef struct {
    uint8_t  chars[4096][8][8];      /* 8x8 4bpp FG/text tiles */
    uint8_t  sprites[4096][16][16];  /* 16x16 4bpp sprites */
    uint8_t  bg_bitmap[256][2048];   /* 4 x 512x256 panoramic rear BG (pen 0..15 top, 16..31 bottom) */
    uint32_t fb[VIGILANT_FB_W * VIGILANT_FB_H];
} VigilantVideo;

int  vigilant_video_load_roms(VigilantVideo *v, const char *rom_dir);
void vigilant_video_render_frame(VigilantVideo *v, const Z80CPU *cpu, const VigilantHW *hw);
int  vigilant_video_save_ppm(const VigilantVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* VIGILANT_VIDEO_H */

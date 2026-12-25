#ifndef DORUNRUN_VIDEO_H
#define DORUNRUN_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Do! Run Run screen (MAME docastle.cpp): ROT0 240x192 (crops 8px left & right of 256x192) */
#define DORUNRUN_FB_W 240
#define DORUNRUN_FB_H 192

typedef struct {
    uint8_t  tiles[512][8][8];    /* 512 8x8 4bpp packed MSB tiles */
    uint8_t  sprites[256][16][16];/* 256 16x16 4bpp packed MSB sprites */
    uint32_t palette[512];        /* 0xFFRRGGBB (256 PROM colors, duplicated across bit 3) */
    uint8_t  prio[DORUNRUN_FB_H][256];
    uint32_t fb[DORUNRUN_FB_W * DORUNRUN_FB_H];
} DorunrunVideo;

int  dorunrun_video_load_roms(DorunrunVideo *v, const char *rom_dir);
void dorunrun_video_render_frame(DorunrunVideo *v, const Z80CPU *cpu, const DorunrunHW *hw);
int  dorunrun_video_save_ppm(const DorunrunVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* DORUNRUN_VIDEO_H */

#ifndef GBERET_VIDEO_H
#define GBERET_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GBERET_FB_W 256
#define GBERET_FB_H 224

typedef struct {
    uint32_t palette[32];         /* 0xFFRRGGBB master palette from 577h09.2f */
    uint8_t  tile_lut[256];       /* 577h11.6f (character color lookup table) */
    uint8_t  spr_lut[256];        /* 577h10.5f (sprite color lookup table) */
    uint8_t  tiles[512][8][8];    /* pre-decoded 4bpp 8x8 background/fg tiles */
    uint8_t  sprites[512][16][16];/* pre-decoded 4bpp 16x16 sprites */
    uint32_t fb[GBERET_FB_W * GBERET_FB_H];
} GberetVideo;

int  gberet_video_load_roms(GberetVideo *v, const char *rom_dir);
void gberet_video_render_frame(GberetVideo *v, const Z80CPU *cpu, const GberetHW *hw);
int  gberet_video_save_ppm(const GberetVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* GBERET_VIDEO_H */

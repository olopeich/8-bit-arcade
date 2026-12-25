#ifndef BAGMAN_VIDEO_H
#define BAGMAN_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bagman screen layout (MAME bagman.h): ROT270 of 256x224 visible -> 224x256 portrait */
#define BAGMAN_FB_W   224
#define BAGMAN_FB_H   256
#define BAGMAN_VIS_Y0 16
#define BAGMAN_VIS_Y1 240

typedef struct {
    uint8_t  tiles[2][512][8][8];  /* 2 banks x 512 chars, 8x8 2bpp */
    uint8_t  sprites[128][16][16]; /* 128 sprites, 16x16 2bpp (from gfx1) */
    uint32_t palette[64];          /* 0xFFRRGGBB resistor-network palette */
    uint8_t  native_idx[256 * 256];
    uint32_t fb[BAGMAN_FB_W * BAGMAN_FB_H];
} BagmanVideo;

int  bagman_video_load_roms(BagmanVideo *v, const char *rom_dir);
void bagman_video_render_frame(BagmanVideo *v, const Z80CPU *cpu, const BagmanHW *hw);
int  bagman_video_save_ppm(const BagmanVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* BAGMAN_VIDEO_H */

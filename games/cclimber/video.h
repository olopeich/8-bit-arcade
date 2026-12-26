#ifndef CCLIMBER_VIDEO_H
#define CCLIMBER_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CCLIMBER_NATIVE_W 256
#define CCLIMBER_NATIVE_H 224
#define CCLIMBER_VIS_Y0   16
#define CCLIMBER_VIS_Y1   240 /* exclusive (scanlines 16..239) */

/* Horizontal ROT0 output framebuffer */
#define CCLIMBER_FB_W 256
#define CCLIMBER_FB_H 224

typedef struct {
    uint8_t  tiles[1024][8][8];      /* 2 bpp characters (from tile ROM) */
    uint8_t  sprites[256][16][16];   /* 2 bpp 16x16 sprites (from tile ROM) */
    uint8_t  bs_tiles[256][8][8];    /* 2 bpp 8x8 bigsprite tiles */
    uint32_t palette[96];            /* 16*4 + 8*4 entries (0xFFRRGGBB) */

    uint8_t  native_idx[256 * 256];
    uint32_t fb[CCLIMBER_FB_W * CCLIMBER_FB_H];
} CclimberVideo;

int  cclimber_video_load_roms(CclimberVideo *v, const char *rom_dir);
void cclimber_video_render_frame(CclimberVideo *v, const Z80CPU *cpu, const CclimberHW *hw);
int  cclimber_video_save_ppm(const CclimberVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* CCLIMBER_VIDEO_H */

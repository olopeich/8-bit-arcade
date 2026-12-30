#ifndef GUNSMOKE_VIDEO_H
#define GUNSMOKE_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GUNSMOKE_NATIVE_W 256
#define GUNSMOKE_NATIVE_H 224
#define GUNSMOKE_FB_W     224
#define GUNSMOKE_FB_H     256

typedef struct {
    uint32_t indirect[256];         /* 0xFFRRGGBB from RGB 4-4-4 PROMs (g-01..g-03) */
    uint8_t  char_ctab[128];        /* g-04.09d | 0x40 (0x4F = transparent) */
    uint8_t  tile_ctab[256];        /* g-06.14a | ((g-07.15a & 0x03) << 4) */
    uint8_t  spr_ctab[256];         /* g-09.09f | ((g-08.08f & 0x07) << 4) | 0x80 */

    uint8_t  chars[1024][8][8];     /* 2-bpp 8x8 foreground chars */
    uint8_t  tiles[512][32][32];    /* 4-bpp 32x32 background tiles */
    uint8_t  sprites[2048][16][16]; /* 4-bpp 16x16 sprites */
    uint8_t  bgtiles[0x8000];       /* gs14.11c ROM tilemap (2048x8) */

    uint32_t native_fb[GUNSMOKE_NATIVE_W * GUNSMOKE_NATIVE_H];
    uint32_t fb[GUNSMOKE_FB_W * GUNSMOKE_FB_H];
} GunsmokeVideo;

int  gunsmoke_video_load_roms(GunsmokeVideo *v, const char *rom_dir);
void gunsmoke_video_render_frame(GunsmokeVideo *v, const Z80CPU *cpu, const GunsmokeHW *hw);
int  gunsmoke_video_save_ppm(const GunsmokeVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* GUNSMOKE_VIDEO_H */

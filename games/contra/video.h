#ifndef CONTRA_VIDEO_H
#define CONTRA_VIDEO_H

#include <stdint.h>
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Native screen is 280x224 (visible rows 16..239), rotated 90 deg CW (ROT90) -> 224x280 */
#define CONTRA_NAT_W 280
#define CONTRA_NAT_H 224
#define CONTRA_FB_W  224
#define CONTRA_FB_H  280

#define CONTRA_TILES_PER_CHIP 16384

typedef struct {
    uint8_t  gfx[2][CONTRA_TILES_PER_CHIP][64]; /* 8x8 4bpp packed MSB decoded pixels (0..15) */
    uint8_t  proms[4][256];                     /* 0:spr0, 1:tile0, 2:spr1, 3:tile1 */
    uint32_t nat[CONTRA_NAT_W * CONTRA_NAT_H];
    uint32_t fb[CONTRA_FB_W * CONTRA_FB_H];
} ContraVideo;

int  contra_video_load_roms(ContraVideo *v, const char *rom_dir);
void contra_video_render(ContraVideo *v, const uint8_t *cpu_mem, const ContraHW *hw);
int  contra_video_save_ppm(const ContraVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* CONTRA_VIDEO_H */

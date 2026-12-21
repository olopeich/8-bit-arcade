#ifndef TROJAN_VIDEO_H
#define TROJAN_VIDEO_H

#include <stdint.h>

#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Trojan visible resolution (ROT0, 256x240, y=8..247) */
#define TROJAN_FB_W 256
#define TROJAN_FB_H 240

typedef struct {
    /* Pre-decoded planar graphics */
    uint8_t  chars[1024][8][8];     /* gfx1: 2-bpp 8x8 foreground chars */
    uint8_t  bg1[2048][16][16];     /* gfx2: 4-bpp 16x16 BG1 tiles */
    uint8_t  sprites[2048][16][16]; /* gfx3: 4-bpp 16x16 sprites */
    uint8_t  bg2[512][16][16];      /* gfx4: 4-bpp 16x16 BG2 parallax tiles */
    uint8_t  bg2_map[0x8000];       /* gfx5: tb_23.9n BG2 ROM tilemap */

    /* Dynamic 1024-entry RGBx_444 palette (0xF000 ext, 0xF400 base) */
    uint32_t palette[1024];

    /* Output ARGB32 framebuffer */
    uint32_t fb[TROJAN_FB_W * TROJAN_FB_H];
} TrojanVideo;

int  trojan_video_load_roms(TrojanVideo *v, const char *rom_dir);
void trojan_video_render_frame(TrojanVideo *v, const Z80CPU *cpu, const TrojanHW *hw);
int  trojan_video_save_ppm(const TrojanVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* TROJAN_VIDEO_H */

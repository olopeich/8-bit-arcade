#ifndef KUNGFUM_VIDEO_H
#define KUNGFUM_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Kung-Fu Master (Irem M62) visible framebuffer: 256x256 horizontal (ROT0) */
#define KUNGFUM_FB_W 256
#define KUNGFUM_FB_H 256

typedef struct {
    uint8_t  gfx_chr[0x6000];      /* g-4c/4d/4e (1024 tiles, 8x8x3 planar) */
    uint8_t  gfx_spr[0x18000];     /* b-4k..b-4a (1024 sprites, 16x16x3 planar) */
    uint8_t  spr_height_prom[0x20];/* b-5f-.bin */
    uint8_t  chr_prom[0x300];      /* g-1j/1f/1h */
    uint8_t  spr_prom[0x300];      /* b-1m/1n/1l */

    /* Pre-decoded pixels (0..7) */
    uint8_t  chr_px[1024][8 * 8];
    uint8_t  spr_px[1024][16 * 16];

    /* Amplified 0x00RRGGBB palettes */
    uint32_t chr_pal[256];
    uint32_t spr_pal[256];

    uint32_t fb[KUNGFUM_FB_W * KUNGFUM_FB_H];
} KungfumVideo;

int  kungfum_video_load_roms(KungfumVideo *v, const char *rom_dir);
void kungfum_video_render_frame(KungfumVideo *v, const Z80CPU *cpu, const KungfumHW *hw);
int  kungfum_video_save_ppm(const KungfumVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* KUNGFUM_VIDEO_H */

#ifndef RYGAR_VIDEO_H
#define RYGAR_VIDEO_H

#include <stdint.h>

#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RYGAR_FB_W 256
#define RYGAR_FB_H 224

typedef struct {
    uint8_t  tx_tiles[1024][8][8];   /* cpu_8k.bin (32 KB, 8x8 4bpp) */
    uint8_t  spr_tiles[4096][8][8];  /* vid_6k/6j/6h/6g (128 KB, 8x8 4bpp) */
    uint8_t  fg_tiles[1024][16][16]; /* vid_6p/6o/6n/6l (128 KB, 16x16 4bpp) */
    uint8_t  bg_tiles[1024][16][16]; /* vid_6f/6e/6c/6b (128 KB, 16x16 4bpp) */
    uint32_t pal[1024];
    uint8_t  prio[RYGAR_FB_W * RYGAR_FB_H];
    uint32_t fb[RYGAR_FB_W * RYGAR_FB_H];
} RygarVideo;

int  rygar_video_load_roms(RygarVideo *v, const char *rom_dir);
void rygar_video_render_frame(RygarVideo *v, const Z80CPU *cpu, const RygarHW *hw);
int  rygar_video_save_ppm(const RygarVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* RYGAR_VIDEO_H */

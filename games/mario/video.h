#ifndef MARIO_VIDEO_H
#define MARIO_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MARIO_FB_W 256
#define MARIO_FB_H 224

typedef struct {
    uint8_t  tiles[512][8][8];      /* 512 8x8 2bpp chars */
    uint8_t  sprites[256][16][16];  /* 256 16x16 3bpp sprites */
    uint32_t palette[256];
    uint32_t fb[MARIO_FB_W * MARIO_FB_H];
} MarioVideo;

int  mario_video_load_roms(MarioVideo *v, const char *rom_dir);
void mario_video_render_frame(MarioVideo *v, const Z80CPU *cpu, const MarioHW *hw);
int  mario_video_save_ppm(const MarioVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* MARIO_VIDEO_H */

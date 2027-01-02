#ifndef FROGGER_VIDEO_H
#define FROGGER_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FROGGER_FB_W 224
#define FROGGER_FB_H 256

typedef struct {
    uint8_t  gfx1[0x1000];  /* 2 KB plane 0 (607) + 2 KB plane 1 (606, D0<->D1 swapped) */
    uint8_t  prom[0x0020];  /* pr-91.6l */
    uint32_t palette[32];
    uint32_t fb[FROGGER_FB_W * FROGGER_FB_H];
} FroggerVideo;

int  frogger_video_load_roms(FroggerVideo *v, const char *rom_dir);
void frogger_video_render_frame(FroggerVideo *v, const Z80CPU *cpu, const FroggerHW *hw);
int  frogger_video_save_ppm(const FroggerVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* FROGGER_VIDEO_H */

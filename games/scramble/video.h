#ifndef SCRAMBLE_VIDEO_H
#define SCRAMBLE_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SCRAMBLE_FB_W        224
#define SCRAMBLE_FB_H        256
#define SCRAMBLE_STAR_PERIOD ((1u << 17) - 1u)

typedef struct {
    uint8_t  gfx1[0x1000];  /* 2 KB plane 0 (c2.5f) + 2 KB plane 1 (c1.5h) */
    uint8_t  prom[0x0020];  /* c01s.6e */
    uint32_t palette[32];
    uint32_t star_color[64];
    uint8_t  stars[SCRAMBLE_STAR_PERIOD];
    uint32_t star_origin;
    uint32_t fb[SCRAMBLE_FB_W * SCRAMBLE_FB_H];
} ScrambleVideo;

int  scramble_video_load_roms(ScrambleVideo *v, const char *rom_dir);
void scramble_video_reset(ScrambleVideo *v);
void scramble_video_advance_stars(ScrambleVideo *v, uint8_t flip_x);
void scramble_video_render_frame(ScrambleVideo *v, const Z80CPU *cpu, const ScrambleHW *hw);
int  scramble_video_save_ppm(const ScrambleVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* SCRAMBLE_VIDEO_H */

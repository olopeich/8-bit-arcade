#ifndef MYHERO_VIDEO_H
#define MYHERO_VIDEO_H

#include <stdint.h>

#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MYHERO_FB_W  256
#define MYHERO_FB_H  224
#define MYHERO_INT_W 512
#define MYHERO_INT_H 224

struct MyheroHW;

typedef struct MyheroVideo {
    uint8_t  tile_pix[2048][64];               /* Pre-decoded 3-bpp 8x8 tiles (0..7) */
    uint8_t  sprites[0x10000];                 /* 2 banks x 32 KB 4-bpp sprite ROM */
    uint8_t  lookup_prom[0x0100];              /* pr-5317.76 priority/collision PROM */
    uint32_t indirect_rgb[256];                /* BBGGGRRR resistor-weighted 0x00RRGGBB */
    uint16_t spr_line_buf[MYHERO_INT_H][MYHERO_INT_W]; /* Internal 512x224 sprite buffer */
    uint32_t fb[MYHERO_FB_W * MYHERO_FB_H];        /* Output 256x224 0x00RRGGBB */
} MyheroVideo;

int  myhero_video_load_roms(MyheroVideo *v, const char *rom_dir);
void myhero_video_render_lines(MyheroVideo *v, const Z80CPU *cpu, struct MyheroHW *hw,
                             int y_start, int y_end);
int  myhero_video_save_ppm(const MyheroVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* MYHERO_VIDEO_H */

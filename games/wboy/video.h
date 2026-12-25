#ifndef WBOY_VIDEO_H
#define WBOY_VIDEO_H

#include <stdint.h>

#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WBOY_FB_W  256
#define WBOY_FB_H  224
#define WBOY_INT_W 512
#define WBOY_INT_H 224

struct WboyHW;

typedef struct WboyVideo {
    uint8_t  tile_pix[2048][64];               /* Pre-decoded 3-bpp 8x8 tiles (0..7) */
    uint8_t  sprites[0x10000];                 /* 2 banks x 32 KB 4-bpp sprite ROM */
    uint8_t  lookup_prom[0x0100];              /* pr-5317.76 priority/collision PROM */
    uint32_t indirect_rgb[256];                /* BBGGGRRR resistor-weighted 0x00RRGGBB */
    uint16_t spr_line_buf[WBOY_INT_H][WBOY_INT_W]; /* Internal 512x224 sprite buffer */
    uint32_t fb[WBOY_FB_W * WBOY_FB_H];        /* Output 256x224 0x00RRGGBB */
} WboyVideo;

int  wboy_video_load_roms(WboyVideo *v, const char *rom_dir);
void wboy_video_render_lines(WboyVideo *v, const Z80CPU *cpu, struct WboyHW *hw,
                             int y_start, int y_end);
int  wboy_video_save_ppm(const WboyVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* WBOY_VIDEO_H */

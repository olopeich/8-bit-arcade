#ifndef CHPLFTB_VIDEO_H
#define CHPLFTB_VIDEO_H

#include <stdint.h>

#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CHPLFTB_FB_W  256
#define CHPLFTB_FB_H  224
#define CHPLFTB_INT_W 512
#define CHPLFTB_INT_H 224

struct ChplftbHW;

typedef struct ChplftbVideo {
    uint8_t  tile_pix[4096][64];                    /* Pre-decoded 3-bpp 8x8 tiles (0..7) */
    uint8_t  sprites[0x20000];                      /* 4 banks x 32 KB 4-bpp sprite ROM */
    uint8_t  lookup_prom[0x0100];                   /* pr5317.28 priority/collision PROM */
    uint32_t indirect_rgb[256];                     /* 12-bit RGB PROMs -> 0x00RRGGBB */
    uint16_t spr_line_buf[CHPLFTB_INT_H][CHPLFTB_INT_W]; /* Internal 512x224 sprite buffer */
    uint32_t fb[CHPLFTB_FB_W * CHPLFTB_FB_H];       /* Output 256x224 0x00RRGGBB */
} ChplftbVideo;

int  chplftb_video_load_roms(ChplftbVideo *v, const char *rom_dir);
void chplftb_video_render_lines(ChplftbVideo *v, const Z80CPU *cpu, struct ChplftbHW *hw,
                                int y_start, int y_end);
int  chplftb_video_save_ppm(const ChplftbVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* CHPLFTB_VIDEO_H */

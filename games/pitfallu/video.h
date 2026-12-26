#ifndef PITFALLU_VIDEO_H
#define PITFALLU_VIDEO_H

#include <stdint.h>

#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PITFALLU_FB_W  256
#define PITFALLU_FB_H  224
#define PITFALLU_INT_W 512
#define PITFALLU_INT_H 224

struct PitfalluHW;

typedef struct PitfalluVideo {
    uint8_t  tile_pix[2048][64];                     /* Pre-decoded 3-bpp 8x8 tiles (0..7) */
    uint8_t  sprites[0x8000];                        /* 1 bank x 32 KB 4-bpp sprite ROM */
    uint8_t  lookup_prom[0x0100];                    /* pr-5317.76 priority/collision PROM */
    uint32_t indirect_rgb[256];                      /* BBGGGRRR resistor-weighted 0x00RRGGBB */
    uint16_t spr_line_buf[PITFALLU_INT_H][PITFALLU_INT_W]; /* Internal 512x224 sprite buffer */
    uint32_t fb[PITFALLU_FB_W * PITFALLU_FB_H];      /* Output 256x224 0x00RRGGBB */
} PitfalluVideo;

int  pitfallu_video_load_roms(PitfalluVideo *v, const char *rom_dir);
void pitfallu_video_render_lines(PitfalluVideo *v, const Z80CPU *cpu, struct PitfalluHW *hw,
                                 int y_start, int y_end);
int  pitfallu_video_save_ppm(const PitfalluVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* PITFALLU_VIDEO_H */

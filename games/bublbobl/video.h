#ifndef BUBLBOBL_VIDEO_H
#define BUBLBOBL_VIDEO_H

#include "cpurt.h"
#include "hw.h"

#include <stdint.h>

#define BUBLBOBL_FB_W    256
#define BUBLBOBL_FB_H    224
#define BUBLBOBL_NUM_GFX 16384 /* 0x80000 / 2 / 16 bytes per 8x8 4bpp tile */

typedef struct {
    /* Pre-decoded 8x8 4bpp tiles (pen 0..15; pen 15 is transparent) */
    uint8_t  tiles[BUBLBOBL_NUM_GFX][64];
    uint8_t  prom[0x0100]; /* a71-25.41 */
    uint32_t fb[BUBLBOBL_FB_W * BUBLBOBL_FB_H];
} BublboblVideo;

int  bublbobl_video_load_roms(BublboblVideo *v, const char *rom_dir);
void bublbobl_video_render_frame(BublboblVideo *v, const Z80CPU *main_cpu, const BublboblHW *hw);
int  bublbobl_video_save_ppm(const BublboblVideo *v, const char *path);

#endif /* BUBLBOBL_VIDEO_H */

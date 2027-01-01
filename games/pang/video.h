#ifndef PANG_VIDEO_H
#define PANG_VIDEO_H

#include "hw.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PANG_SCREEN_W  512
#define PANG_SCREEN_H  256
#define PANG_VIS_X0    64
#define PANG_VIS_Y0    8
#define PANG_FB_W      384
#define PANG_FB_H      240

#define PANG_CHARS_SIZE   0x100000u
#define PANG_SPRITES_SIZE 0x040000u

typedef struct {
    uint8_t  chars_rom[PANG_CHARS_SIZE];
    uint8_t  sprites_rom[PANG_SPRITES_SIZE];
    uint32_t palette[2048];
    uint32_t fb[PANG_FB_W * PANG_FB_H];
} PangVideo;

int  pang_video_load_roms(PangVideo *v, const char *rom_dir);
void pang_video_render_frame(PangVideo *v, const PangHW *hw);
int  pang_video_save_ppm(const PangVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* PANG_VIDEO_H */

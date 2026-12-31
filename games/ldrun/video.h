#ifndef LDRUN_VIDEO_H
#define LDRUN_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LDRUN_FB_W 384
#define LDRUN_FB_H 256

typedef struct {
    uint8_t  gfx_chr[0x06000];
    uint8_t  gfx_spr[0x06000];
    uint8_t  spr_height_prom[0x20];
    uint8_t  chr_prom[0x300];
    uint8_t  spr_prom[0x300];

    uint32_t chr_pal[256];
    uint32_t spr_pal[256];
    uint8_t  chr_px[1024][64];
    uint8_t  spr_px[256][256];

    uint32_t fb[LDRUN_FB_W * LDRUN_FB_H];
} LdrunVideo;

int  ldrun_video_load_roms(LdrunVideo *v, const char *rom_dir);
void ldrun_video_render_frame(LdrunVideo *v, const Z80CPU *cpu, const LdrunHW *hw);
int  ldrun_video_save_ppm(const LdrunVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* LDRUN_VIDEO_H */

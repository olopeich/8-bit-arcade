#ifndef COMMANDO_VIDEO_H
#define COMMANDO_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define COMMANDO_NATIVE_W 256
#define COMMANDO_NATIVE_H 224
#define COMMANDO_FB_W     224
#define COMMANDO_FB_H     256

typedef struct {
    uint32_t palette[256];          /* 0xFFRRGGBB from RGB 4-4-4 PROMs */
    uint8_t  chars[1024][8][8];     /* 2bpp foreground text (colors 192..255) */
    uint8_t  tiles[1024][16][16];   /* 3bpp background tiles (colors 0..127) */
    uint8_t  sprites[768][16][16];  /* 4bpp sprites (colors 128..191) */
    uint32_t native_fb[COMMANDO_NATIVE_W * COMMANDO_NATIVE_H];
    uint32_t fb[COMMANDO_FB_W * COMMANDO_FB_H];
} CommandoVideo;

int  commando_video_load_roms(CommandoVideo *v, const char *rom_dir);
void commando_video_render_frame(CommandoVideo *v, const Z80CPU *cpu, const CommandoHW *hw);
int  commando_video_save_ppm(const CommandoVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* COMMANDO_VIDEO_H */

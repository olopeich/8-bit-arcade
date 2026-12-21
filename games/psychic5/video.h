#ifndef PSYCHIC5_VIDEO_H
#define PSYCHIC5_VIDEO_H

#include <stdint.h>
#include "cpurt.h"
#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PSYCHIC5_NATIVE_W 256
#define PSYCHIC5_NATIVE_H 224
#define PSYCHIC5_FB_W     224
#define PSYCHIC5_FB_H     256

typedef struct {
    uint8_t  sprites[1024][16][16]; /* gfx1: p5b + p5c */
    uint8_t  bg_tiles[1024][16][16];/* gfx2: p5g + p5h */
    uint8_t  fg_chars[1024][8][8];  /* gfx3: p5f */
    uint32_t bg_pal[256];           /* effective blended BG palette 0xFFRRGGBB */
    uint32_t sp_pal[256];           /* sprite ARGB palette (low nibble of alpha in bits 24..27) */
    uint32_t tx_pal[256];           /* foreground RGB palette 0xFFRRGGBB */
    uint32_t native_fb[PSYCHIC5_NATIVE_W * PSYCHIC5_NATIVE_H];
    uint32_t fb[PSYCHIC5_FB_W * PSYCHIC5_FB_H];
} Psychic5Video;

int  psychic5_video_load_roms(Psychic5Video *v, const char *rom_dir);
void psychic5_video_render_frame(Psychic5Video *v, const Z80CPU *cpu, Psychic5HW *hw);
int  psychic5_video_save_ppm(const Psychic5Video *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* PSYCHIC5_VIDEO_H */

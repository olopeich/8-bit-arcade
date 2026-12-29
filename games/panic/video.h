#ifndef PANIC_VIDEO_H
#define PANIC_VIDEO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Space Panic (Universal 1980) video renderer (BSD-3-Clause).
 * Reference specification: MAME src/mame/universal/cosmic_v.cpp.
 * Native visible area: 256x192 (y in 32..223), ROT270 -> 192x256.
 */

#define PANIC_NATIVE_W 256
#define PANIC_NATIVE_H 192
#define PANIC_FB_W     192
#define PANIC_FB_H     256

typedef struct {
    uint8_t  gfx1[0x2000];      /* spcpanic.11, .12, .10, .9 */
    uint8_t  prom[0x0020];      /* 82s123.sp */
    uint8_t  user1[0x0800];     /* spcpanic.8 color map */
    uint32_t bg_palette[16];
    uint32_t sprite_palette[8 * 4];
    uint8_t  sprites16[128][16][16];
    uint8_t  sprites32[32][32][32];
    uint32_t native_fb[PANIC_NATIVE_W * PANIC_NATIVE_H];
    uint32_t fb[PANIC_FB_W * PANIC_FB_H];
} PanicVideo;

int             panic_video_load_roms(PanicVideo *v, const char *rom_dir);
void            panic_video_reset(PanicVideo *v);
void            panic_video_render(PanicVideo *v, const uint8_t *mem,
                                   const uint8_t spriteram[32],
                                   const uint8_t color_regs[3],
                                   uint8_t flip_screen);
const uint32_t *panic_video_framebuffer(const PanicVideo *v);
int             panic_video_save_ppm(const PanicVideo *v, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* PANIC_VIDEO_H */

#ifndef HUNCHBKS_VIDEO_H
#define HUNCHBKS_VIDEO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Galaxian/Scramble video renderer for Hunchback (ROT90 -> 224x256).
 * Reference specification: MAME src/mame/galaxian/galaxold_v.cpp & scramble.cpp.
 */

#define HUNCHBKS_FB_W 224
#define HUNCHBKS_FB_H 256

struct HunchbksHW;

void            hunchbks_video_init(const struct HunchbksHW *hw);
void            hunchbks_video_render(const struct HunchbksHW *hw);
const uint32_t *hunchbks_video_framebuffer(void);
int             hunchbks_video_save_ppm(const char *path);

#ifdef __cplusplus
}
#endif

#endif /* HUNCHBKS_VIDEO_H */

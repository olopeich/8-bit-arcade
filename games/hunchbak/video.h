#ifndef HUNCHBAK_VIDEO_H
#define HUNCHBAK_VIDEO_H

#include <stdint.h>

#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* CVS visible area is 240x248 (x: 0..239, y: 8..255), rotated ROT90 -> 248x240 */
#define HUNCHBAK_FB_W 248
#define HUNCHBAK_FB_H 240

void            hunchbak_video_init(const HunchbakHW *hw);
void            hunchbak_video_render(HunchbakHW *hw);
const uint32_t *hunchbak_video_framebuffer(void);
int             hunchbak_video_save_ppm(const char *path);

#ifdef __cplusplus
}
#endif

#endif /* HUNCHBAK_VIDEO_H */

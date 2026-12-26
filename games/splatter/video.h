#ifndef SPLATTER_VIDEO_H
#define SPLATTER_VIDEO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SPLATTER_FB_W 288
#define SPLATTER_FB_H 224

#define SPLATTER_TMAP_CHR_SIZE  0x0C0000u /* 768 KB */
#define SPLATTER_TMAP_MASK_SIZE 0x020000u /* 128 KB */
#define SPLATTER_SPRITE_SIZE    0x100000u /* 1 MB */

typedef struct {
    /* CUS116 palette RAM (3 x 8 KB) + internal regs */
    uint8_t  pal_r[0x2000];
    uint8_t  pal_g[0x2000];
    uint8_t  pal_b[0x2000];
    uint16_t c116_regs[8];

    /* CUS123 tilemap VRAM (32 KB) + control regs (32 B) */
    uint8_t  vram[0x8000];
    uint8_t  tmap_ctrl[0x20];
    uint16_t tmap_pal_base[6];
    uint8_t  tmap_enable[6];

    /* CUS39 sprite RAM (2 KB) + latches */
    uint8_t  spriteram[0x800];
    uint8_t  copy_sprites;
    uint8_t  flip_screen;
} SplatterVideoState;

typedef struct {
    const uint8_t *tmap_chr;
    const uint8_t *tmap_mask;
    const uint8_t *sprite_rom;

    /* CUS116 palette RAM (3 x 8 KB) + internal regs */
    uint8_t  pal_r[0x2000];
    uint8_t  pal_g[0x2000];
    uint8_t  pal_b[0x2000];
    uint16_t c116_regs[8];

    /* CUS123 tilemap VRAM (32 KB) + control regs (32 B) */
    uint8_t  vram[0x8000];
    uint8_t  tmap_ctrl[0x20];
    uint16_t tmap_pal_base[6];
    uint8_t  tmap_enable[6];

    /* CUS39 sprite RAM (2 KB) + latches */
    uint8_t  spriteram[0x800];
    uint8_t  copy_sprites;
    uint8_t  flip_screen;

    /* Scratch & final ARGB framebuffer (ROT180 applied on output) */
    uint16_t pen_buf[SPLATTER_FB_W * SPLATTER_FB_H];
    uint8_t  pri_buf[SPLATTER_FB_W * SPLATTER_FB_H];
    uint32_t fb[SPLATTER_FB_W * SPLATTER_FB_H];
} SplatterVideo;

void    splatter_video_init(SplatterVideo *v,
                            const uint8_t *tmap_chr,
                            const uint8_t *tmap_mask,
                            const uint8_t *sprite_rom);
void    splatter_video_reset(SplatterVideo *v);

uint8_t splatter_video_c116_r(const SplatterVideo *v, uint16_t off);
void    splatter_video_c116_w(SplatterVideo *v, uint16_t off, uint8_t val);

uint8_t splatter_video_c123_vram_r(const SplatterVideo *v, uint16_t off);
void    splatter_video_c123_vram_w(SplatterVideo *v, uint16_t off, uint8_t val);

uint8_t splatter_video_c123_ctrl_r(const SplatterVideo *v, uint16_t off);
void    splatter_video_c123_ctrl_w(SplatterVideo *v, uint16_t off, uint8_t val);

uint8_t splatter_video_spriteram_r(const SplatterVideo *v, uint16_t off);
void    splatter_video_spriteram_w(SplatterVideo *v, uint16_t off, uint8_t val);

void    splatter_video_copy_sprites(SplatterVideo *v);
void    splatter_video_render(SplatterVideo *v);

void    splatter_video_get_save(const SplatterVideo *v, SplatterVideoState *out);
void    splatter_video_set_save(SplatterVideo *v, const SplatterVideoState *in);

#ifdef __cplusplus
}
#endif

#endif /* SPLATTER_VIDEO_H */

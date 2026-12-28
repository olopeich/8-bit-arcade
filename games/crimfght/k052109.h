#ifndef CRIMFGHT_K052109_H
#define CRIMFGHT_K052109_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Konami K052109 / K051962 3-layer 64x32 tilemap generator
 * modeled after MAME src/mame/konami/k052109.cpp (BSD-3-Clause).
 */
typedef struct {
    uint8_t ram[0x4000];
    uint8_t charrombank[4];
    uint8_t charrombank_2[4];
    uint8_t tileflip_enable;
    uint8_t irq_control;
    uint8_t romsubbank;
    uint8_t scrollctrl;
    uint8_t addrmap;
    uint8_t rmrd_line;
    uint8_t pad[2];
} K052109State;

typedef struct {
    K052109State st;
    uint8_t      raw_rom[0x80000];      /* 512 KB interleaved ROM_LOAD32_WORD */
    uint8_t      tiles[16384][64];      /* decoded 8x8 4-bpp tiles */
} K052109;

int     k052109_load_roms(K052109 *k, const char *rom_dir,
                          const char *rom_lo, const char *rom_hi);
void    k052109_reset(K052109 *k);
uint8_t k052109_read(const K052109 *k, uint16_t offset);
void    k052109_write(K052109 *k, uint16_t offset, uint8_t data);

/* Draw one layer (0=FIX, 1=A, 2=B) into 320x224 framebuffer & priority buffer.
 * Visible screen region is x=0..319, y=16..239.
 * Stamps (1u << prio_val) into prio_buf for drawn (or opaque) pixels.
 */
void k052109_draw_layer(const K052109 *k, const uint32_t *pal_rgb,
                        uint32_t *fb, uint8_t *prio_buf,
                        int layer, int opaque, uint8_t prio_val);

#ifdef __cplusplus
}
#endif

#endif /* CRIMFGHT_K052109_H */

#ifndef CRIMFGHT_K051960_H
#define CRIMFGHT_K051960_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Konami K051960 / K051937 sprite generator
 * modeled after MAME src/mame/konami/k051960.cpp (BSD-3-Clause).
 */
typedef struct {
    uint8_t  ram[0x400];
    uint8_t  buffer[0x400];
    uint8_t  spriterombank[3];
    uint8_t  romoffset;
    uint8_t  control;
    uint8_t  shadow_config;
    uint16_t pad;
    uint64_t busy_until_cycle;
} K051960State;

typedef struct {
    K051960State st;
    uint8_t      raw_rom[0x100000];  /* 1 MB interleaved ROM_LOAD32_WORD */
    uint8_t      sprites[8192][256]; /* decoded 16x16 4-bpp sprites */
} K051960;

int     k051960_load_roms(K051960 *s, const char *rom_dir,
                          const char *rom_lo, const char *rom_hi);
void    k051960_reset(K051960 *s);
uint8_t k051960_r(K051960 *s, uint16_t offset);
void    k051960_w(K051960 *s, uint16_t offset, uint8_t data);
uint8_t k051937_r(K051960 *s, uint16_t offset, uint64_t cpu_cycles);
void    k051937_w(K051960 *s, uint16_t offset, uint8_t data);

/* Run VBlank DMA copy and return 1 if IRQ should be asserted */
int  k051960_on_vblank(K051960 *s, uint64_t cpu_cycles);

/* Draw priority-sorted K051960 sprites into 320x224 framebuffer */
void k051960_draw_sprites(const K051960 *s, const uint32_t *pal_rgb,
                          uint32_t *fb, uint8_t *prio_buf);

#ifdef __cplusplus
}
#endif

#endif /* CRIMFGHT_K051960_H */

#ifndef GNG_HW_H
#define GNG_HW_H

#include <stdint.h>
#include "m6809rt.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /* Palette RAM (RGBx_444 split across 0x3800..0x38FF ext and 0x3900..0x39FF base) */
    uint8_t  palette_ext[256];
    uint8_t  palette_base[256];

    /* Background scroll registers (0x3B08..0x3B0B, little-endian 16-bit) */
    uint8_t  scrollx[2];
    uint8_t  scrolly[2];

    /* Buffered sprite RAM copied from 0x1E00..0x1FFF on write to 0x3C00 */
    uint8_t  spriteram_buf[0x200];

    /* LS259 mainlatch at 0x3D00..0x3D07 */
    uint8_t  mainlatch;
    uint8_t  flip_screen;

    /* Sound command latch at 0x3A00 */
    uint8_t  sound_latch;

    /* Active ROM bank (0..4) mapped at 0x4000..0x5FFF */
    uint8_t  rom_bank;

    /* Diagnostics */
    uint64_t irq_count;
    uint64_t bank_switches;
    uint64_t sprite_dma_count;
    uint64_t sound_cmd_count;
} GngHWSave;

typedef struct {
    GngHWSave state;

    /* Live input & DIP switch ports (active-LOW, idle 0xFF) */
    uint8_t   system_in;
    uint8_t   p1_in;
    uint8_t   p2_in;
    uint8_t   dsw1;
    uint8_t   dsw2;

    /* Pointer to the 5 x 8 KB ROM banks (non-serialized) */
    const uint8_t (*rom_banks)[0x2000];

    /* Optional audio subsystem pointer (non-serialized) */
    void *audio;
} GngHW;

void    gng_hw_reset(GngHW *hw, M6809CPU *cpu, const uint8_t (*rom_banks)[0x2000]);
void    gng_hw_attach(M6809CPU *cpu, GngHW *hw);
uint8_t gng_hw_read(M6809CPU *c, uint16_t addr);
void    gng_hw_write(M6809CPU *c, uint16_t addr, uint8_t val);

#ifdef __cplusplus
}
#endif

#endif /* GNG_HW_H */

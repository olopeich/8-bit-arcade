#ifndef KUNGFUM_HW_H
#define KUNGFUM_HW_H

#include <stdint.h>
#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Kung-Fu Master (Irem M62) timing from MAME m62.cpp:955-969:
 *   Main Z80 = 18.432 MHz / 6 = 3.072 MHz
 *   Screen   = 18.432 MHz / 3 / (384 * 284) = 56.3380 Hz
 *   Cycles/frame = (384 * 284) / 2 = 54,528 (exact)
 */
#define KUNGFUM_CYCLES_PER_FRAME 54528u

typedef struct {
    uint8_t  spriteram[256]; /* 0xC000-0xC0FF write-only */
    uint16_t hscroll;        /* 0xA000 low, 0xB000 high */
    uint8_t  flipscreen;

    /* Active-low input ports (m62.cpp:371-453) */
    uint8_t  sys;
    uint8_t  p1;
    uint8_t  p2;
    uint8_t  dsw1;
    uint8_t  dsw2;

    uint8_t  coin_prev;
    uint8_t  coin_pulse;

    /* Stats */
    uint64_t main_irqs;
    uint64_t snd_cmds;

    /* Runtime link (cleared on savestate) */
    KungfumAudio *audio;
} KungfumHW;

void kungfum_hw_init(KungfumHW *hw);
void kungfum_hw_attach(Z80CPU *cpu, KungfumHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* KUNGFUM_HW_H */

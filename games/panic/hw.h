#ifndef PANIC_HW_H
#define PANIC_HW_H

#include <stdint.h>
#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

struct PanicAudio;

/* Clean-room Space Panic (Universal 1980) hardware state (BSD-3-Clause).
 * Reference specification: MAME src/mame/universal/cosmic.cpp.
 */

typedef struct PanicHW {
    uint8_t spriteram[32];  /* 0x6000..0x601F (write-only, 8 sprites x 4 B) */
    uint8_t color_regs[3];  /* 0x700C..0x700E */
    uint8_t flip_screen;    /* 0x700F */

    /* Active-LOW input ports (0x6800..0x6803) */
    uint8_t p1;
    uint8_t p2;
    uint8_t dsw;
    uint8_t system;

    uint8_t coin_prev;
    uint8_t coin_pulse;

    struct PanicAudio *audio;

    uint64_t irq0_count;
    uint64_t irq1_count;
} PanicHW;

void panic_hw_init(PanicHW *hw);
void panic_hw_attach(Z80CPU *cpu, PanicHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* PANIC_HW_H */

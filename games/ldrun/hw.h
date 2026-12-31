#ifndef LDRUN_HW_H
#define LDRUN_HW_H

#include <stdint.h>
#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Lode Runner (Irem M62) timing from MAME m62.cpp:931-942:
 *   Main Z80     = 24.0 MHz / 6 = 4.0 MHz
 *   Screen       = 24.0 MHz / 3 / (512 * 284) = 55.0176056 Hz
 *   Cycles/frame = (512 * 284) / 2 = 72,704 (exact)
 */
#define LDRUN_CYCLES_PER_FRAME 72704u

typedef struct {
    uint8_t     spriteram[256]; /* 0xC000-0xC0FF write-only */
    uint8_t     flipscreen;

    /* Active-low input ports (m62.cpp:371-418, 481-507) */
    uint8_t     sys;
    uint8_t     p1;
    uint8_t     p2;
    uint8_t     dsw1;
    uint8_t     dsw2;

    uint8_t     coin_prev;
    uint8_t     coin_pulse;

    /* Stats */
    uint64_t    main_irqs;
    uint64_t    snd_cmds;

    /* Runtime link (cleared on savestate) */
    LdrunAudio *audio;
} LdrunHW;

void ldrun_hw_init(LdrunHW *hw);
void ldrun_hw_attach(Z80CPU *cpu, LdrunHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* LDRUN_HW_H */

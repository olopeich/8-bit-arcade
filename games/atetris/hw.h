#ifndef ATETRIS_HW_H
#define ATETRIS_HW_H

#include <stdint.h>

#include "m6502rt.h"
#include "slapstic.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Atari Tetris timing from MAME atetris.cpp:
 *   MASTER_CLOCK = 14.318181 MHz
 *   6502 CPU     = MASTER_CLOCK / 8 = 1.789772625 MHz
 *   Pixel clock  = MASTER_CLOCK / 2 = 7.1590905 MHz
 *   HTOTAL=456, VTOTAL=262 -> 59.922743 Hz
 *   Cycles/line  = 456 / 4 = 114, Cycles/frame = 114 * 262 = 29868
 */
#define ATETRIS_CYCLES_PER_LINE  114u
#define ATETRIS_LINES_PER_FRAME  262u
#define ATETRIS_CYCLES_PER_FRAME 29868u
#define ATETRIS_TARGET_HZ        (14318181.0 / (2.0 * 456.0 * 262.0))

typedef struct {
    Slapstic101 slapstic;
    uint8_t     eeprom[512];
    uint8_t     eeprom_unlocked;
    uint8_t     vblank;
    uint8_t     coin_counters;
    uint8_t     pad;
} AtetrisHWState;

typedef struct {
    AtetrisHWState state;
    const uint8_t *prg_rom; /* full 64 KB 136066-1100.45f */
    AtetrisAudio  *audio;
    uint8_t        in0_buttons; /* coins + DIPs (WITHOUT bit 6 VBlank) */
    uint8_t        in1;
    uint64_t       irq_count;
} AtetrisHW;

void atetris_hw_reset(AtetrisHW *hw);
void atetris_hw_attach(M6502CPU *cpu, AtetrisHW *hw);
void atetris_hw_run_frame(M6502CPU *cpu, AtetrisHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* ATETRIS_HW_H */

#ifndef CRIMFGHT_HW_H
#define CRIMFGHT_HW_H

#include <stdint.h>

#include "m6809rt.h"
#include "video.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Crime Fighters (GX821) timing from MAME crimfght.cpp:
 *   XTAL = 24.000 MHz
 *   Main Konami 052001 = 24 MHz / 8 = 3.000000 MHz (effective instruction rate)
 *   Pixel clock = 24 MHz / 4 = 6.000000 MHz, HTOTAL=384, VTOTAL=264 -> 59.171598 Hz
 *   Cycles/frame = 3,000,000 / 59.171598 = 50,688 (~50,700)
 */
#define CRIMFGHT_TARGET_HZ        (6000000.0 / (384.0 * 264.0))
#define CRIMFGHT_CYCLES_PER_FRAME 50700u

typedef struct {
    uint8_t palram[0x400]; /* 512 xBGR_555 entries (separate from work RAM at 0x0000..0x03FF) */
    uint8_t woco;          /* SETLN bit 5: 1=palette view active at 0x0000..0x03FF */
    uint8_t rmrd;          /* SETLN bit 6: 1=tile ROM read mode */
    uint8_t init;          /* SETLN bit 7 */
    uint8_t coin_counters;
    uint8_t rom_bank;
} CrimfghtHWState;

typedef struct {
    CrimfghtHWState state;
    const uint8_t  *prg_rom; /* full 128 KB 821r02.f24 */
    CrimfghtVideo  *video;
    CrimfghtAudio  *audio;

    uint8_t in_system;
    uint8_t in_p1;
    uint8_t in_p2;
    uint8_t dsw1;
    uint8_t dsw2;
    uint8_t dsw3_low;

    uint64_t irq_count;
    uint64_t snd_cmds;
    uint64_t bank_switches;
} CrimfghtHW;

void crimfght_hw_reset(CrimfghtHW *hw);
void crimfght_hw_attach(M6809CPU *cpu, CrimfghtHW *hw);
void crimfght_hw_run_frame(M6809CPU *cpu, CrimfghtHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* CRIMFGHT_HW_H */

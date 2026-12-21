#ifndef PSYCHIC5_HW_H
#define PSYCHIC5_HW_H

#include <stdint.h>
#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Psychic 5 timing (MAME psychic5.cpp:1199-1212):
 *   XTAL   = 12.0 MHz
 *   Z80    = XTAL / 2 = 6.0 MHz
 *   HTOTAL = 394, VTOTAL = 282 -> 394 Z80 cycles/line, 111,108 cycles/frame
 *   Refresh = 6,000,000 / (394 * 282) = 54.0015 Hz
 */
#define PSYCHIC5_CYCLES_PER_LINE  394u
#define PSYCHIC5_TOTAL_LINES      282u
#define PSYCHIC5_CYCLES_PER_FRAME (PSYCHIC5_CYCLES_PER_LINE * PSYCHIC5_TOTAL_LINES)

typedef struct {
    uint8_t        bank_latch;
    uint8_t        vram_page;
    uint8_t        f001_latch;
    uint8_t        flip_screen;
    uint8_t        title_screen;

    /* Bank 0 VRAM (0xC000..0xDFFF) */
    uint8_t        bg_videoram[0x1000];
    uint8_t        work_vram[0x1000];

    /* Bank 1 VRAM/IO/Palette (0xC000..0xDFFF) */
    uint8_t        bg_control[5];       /* 0xC308..0xC30C */
    uint8_t        pal_sp[0x200];       /* 0xC400..0xC5FF */
    uint8_t        pal_bg[0x200];       /* 0xC800..0xC9FF */
    uint8_t        pal_tx[0x200];       /* 0xCA00..0xCBFF */
    uint8_t        fg_videoram[0x0800]; /* 0xD000..0xD7FF */

    /* Inputs & DIPs */
    uint8_t        sys;
    uint8_t        p1;
    uint8_t        p2;
    uint8_t        dsw1;
    uint8_t        dsw2;
    uint8_t        coin_prev;
    uint8_t        coin_pulse;

    /* Title-screen background clip state machine (psychic5.cpp:744-788) */
    uint8_t        bg_clip_mode;
    int32_t        sx1;
    int32_t        sy1;
    int32_t        sy2;

    /* IM 0 scanline interrupt timer */
    uint16_t       scanline;
    uint64_t       next_line_cyc;

    /* Diagnostics */
    uint64_t       main_irqs;
    uint64_t       bank_switches;
    uint64_t       vram_switches;
    uint64_t       snd_latch_writes;

    const uint8_t *bankrom;             /* 64 KB p5e (nulled on save) */
    Psychic5Audio *audio;               /* nulled on save */
} Psychic5HW;

void psychic5_hw_init(Psychic5HW *hw, const uint8_t *bankrom);
void psychic5_hw_attach(Z80CPU *cpu, Psychic5HW *hw);
void psychic5_hw_sync_bank(Z80CPU *cpu, const Psychic5HW *hw);
void psychic5_hw_step_frame(Z80CPU *cpu, Psychic5HW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* PSYCHIC5_HW_H */

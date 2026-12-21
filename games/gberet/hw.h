#ifndef GBERET_HW_H
#define GBERET_HW_H

#include <stdint.h>
#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Konami GX577 timing (MAME gberet.cpp:758-774):
 *   XTAL   = 18.432 MHz
 *   Z80    = XTAL / 6 = 3.072 MHz
 *   PIXEL  = XTAL / 3 = 6.144 MHz
 *   HTOTAL = 384, VTOTAL = 264 -> 192 Z80 cycles/scanline, 50,688 cycles/frame
 */
#define GBERET_CYCLES_PER_LINE  192u
#define GBERET_TOTAL_LINES      264u
#define GBERET_CYCLES_PER_FRAME (GBERET_CYCLES_PER_LINE * GBERET_TOTAL_LINES)

typedef struct {
    uint8_t      scroll[0x40];   /* 0xE000..0xE03F K005849 row scroll RAM */
    uint8_t      ctrl[8];        /* 0xE040..0xE047 K005849 control regs */
    uint8_t      flip_screen;
    uint8_t      sound_latch;
    uint8_t      coin_counter;

    uint8_t      p1;             /* 0xF602 active-low */
    uint8_t      p2;             /* 0xF601 active-low */
    uint8_t      sys;            /* 0xF603 active-low */
    uint8_t      dsw1;           /* 0xF600 coinage */
    uint8_t      dsw2;           /* 0xF200 lives/cabinet/bonus/diff/demo */
    uint8_t      dsw3;           /* 0xF400 flip/upright ctrl */

    uint8_t      coin_prev;
    uint8_t      coin_pulse;

    uint8_t      irq_line;       /* K005849 IRQ output */
    uint8_t      firq_line;      /* K005849 FIRQ output (merged into Z80 IRQ0) */

    uint16_t     timer_scanline; /* 0, 16, 32, ..., 240, 256 */
    uint64_t     next_timer_cyc;
    uint64_t     frame_number;

    uint64_t     nmi_count;
    uint64_t     irq_count;
    uint64_t     sound_writes;

    GberetAudio *audio;          /* nulled during save-state */
} GberetHW;

void gberet_hw_init(GberetHW *hw);
void gberet_hw_attach(Z80CPU *cpu, GberetHW *hw);
void gberet_hw_step_frame(Z80CPU *cpu, GberetHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* GBERET_HW_H */

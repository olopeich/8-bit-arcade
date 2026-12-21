#ifndef COMMANDO_HW_H
#define COMMANDO_HW_H

#include <stdint.h>
#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Commando timing (MAME commando.cpp:575-595):
 *   XTAL   = 12.0 MHz
 *   Z80    = XTAL / 4 = 3.0 MHz
 *   PIXEL  = XTAL / 2 = 6.0 MHz
 *   HTOTAL = 384, VTOTAL = 262 -> 192 Z80 cycles/line, 50,304 cycles/frame
 *   Refresh = 6,000,000 / (384 * 262) = 59.6374 Hz
 */
#define COMMANDO_CYCLES_PER_LINE  192u
#define COMMANDO_TOTAL_LINES      262u
#define COMMANDO_CYCLES_PER_FRAME (COMMANDO_CYCLES_PER_LINE * COMMANDO_TOTAL_LINES)

typedef struct {
    uint8_t        irq_prom[0x100]; /* vtb5.6l interrupt timing PROM */
    uint8_t        spr_buf[0x180];  /* Buffered sprite DMA copy (0xFE00..0xFF7F) */

    uint8_t        scroll_x[2];     /* 0xC808..0xC809 */
    uint8_t        scroll_y[2];     /* 0xC80A..0xC80B */
    uint8_t        control;         /* 0xC804 */
    uint8_t        flip_screen;

    uint8_t        sys;             /* 0xC000 active-low */
    uint8_t        p1;              /* 0xC001 active-low */
    uint8_t        p2;              /* 0xC002 active-low */
    uint8_t        dsw1;            /* 0xC003 */
    uint8_t        dsw2;            /* 0xC004 */

    uint8_t        coin_prev;
    uint8_t        coin_pulse;

    uint16_t       scanline;
    uint64_t       next_line_cyc;

    uint64_t       main_irqs;
    uint64_t       spr_dma_count;
    uint64_t       snd_latch_writes;

    CommandoAudio *audio;           /* nulled during save-state */
} CommandoHW;

int  commando_hw_load_roms(CommandoHW *hw, const char *rom_dir);
void commando_hw_init(CommandoHW *hw);
void commando_hw_attach(Z80CPU *cpu, CommandoHW *hw);
void commando_hw_step_frame(Z80CPU *cpu, CommandoHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* COMMANDO_HW_H */

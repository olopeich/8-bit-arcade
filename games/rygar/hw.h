#ifndef RYGAR_HW_H
#define RYGAR_HW_H

#include <stdint.h>

#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Rygar (Tecmo 1986) timing from MAME src/mame/tecmo/tecmo.cpp:1185-1205:
 *   XTAL = 24.0 MHz, Main Z80B = XTAL / 4 = 6.0 MHz
 *   HTOTAL = 384, VTOTAL = 264 -> 59.185606 Hz
 *   Visible area: x = 0..255, y = 16..239 (256x224)
 */
#define RYGAR_TOTAL_LINES      264u
#define RYGAR_VIS_Y_START      16u
#define RYGAR_VIS_Y_END        240u
#define RYGAR_VBLANK_LINE      240u
#define RYGAR_CYCLES_PER_LINE  384u
#define RYGAR_CYCLES_PER_FRAME (RYGAR_TOTAL_LINES * RYGAR_CYCLES_PER_LINE)

#define RYGAR_ROM_BANKS        16u
#define RYGAR_ROM_BANK_SIZE    0x0800u

typedef struct {
    /* Active-high inputs (MAME tecmo.cpp INPUT_PORTS_START( rygar )) */
    uint8_t  joy1;
    uint8_t  buttons1;
    uint8_t  joy2;
    uint8_t  buttons2;
    uint8_t  sys0;
    uint8_t  sys1;
    uint8_t  sys2;
    uint8_t  dswa;
    uint8_t  dswb;
    uint8_t  coin_prev;
    uint8_t  coin_pulse;

    /* MMIO registers */
    uint8_t  fgscroll[3];
    uint8_t  bgscroll[3];
    uint8_t  flip_screen;
    uint8_t  rom_bank;

    /* Per-scanline scroll snapshots for visible lines 16..239 */
    uint16_t line_fg_sx[224];
    uint8_t  line_fg_sy[224];
    uint16_t line_bg_sx[224];
    uint8_t  line_bg_sy[224];

    /* Diagnostics */
    uint64_t main_irqs;
    uint64_t bank_switches;
    uint64_t snd_latch_writes;
    uint64_t watchdog_resets;

    /* Non-owning pointer (cleared in save state) */
    RygarAudio *audio;
} RygarHW;

int  rygar_hw_load_roms(const char *rom_dir);
void rygar_hw_init(RygarHW *hw);
void rygar_hw_attach(Z80CPU *cpu, RygarHW *hw);
void rygar_hw_step_frame(Z80CPU *cpu, RygarHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* RYGAR_HW_H */

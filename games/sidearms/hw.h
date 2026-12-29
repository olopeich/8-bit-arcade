#ifndef SIDEARMS_HW_H
#define SIDEARMS_HW_H

#include <stdint.h>

#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Hyper Dyne Side Arms timing from MAME src/mame/capcom/sidearms.cpp:
 *   XTAL = 16 MHz, Z80 = XTAL / 2 = 8.0 MHz
 *   HTOTAL = 512, VTOTAL = 256 -> 61.03515625 Hz
 *   131,072 Z80 cycles/frame exact
 */
#define SIDEARMS_CYCLES_PER_LINE  512u
#define SIDEARMS_TOTAL_LINES      256u
#define SIDEARMS_CYCLES_PER_FRAME (SIDEARMS_CYCLES_PER_LINE * SIDEARMS_TOTAL_LINES)

#define SIDEARMS_ROM_BANKS        8u
#define SIDEARMS_ROM_BANK_SIZE    0x4000u

typedef struct {
    /* Inputs & DIP switches (active-low except IN0 bit 3 vblank) */
    uint8_t  in0;
    uint8_t  in1;
    uint8_t  in2;
    uint8_t  dsw0;
    uint8_t  dsw1;
    uint8_t  dsw2;
    uint8_t  coin_prev;
    uint8_t  coin_pulse;

    /* ROM banking & video control */
    uint8_t  rom_bank;
    uint8_t  bgon;
    uint8_t  objon;
    uint8_t  staron;
    uint8_t  charon;
    uint8_t  flipon;

    /* Starfield counter state (74LS74A / 74LS191) */
    uint32_t hflop_74a_n;
    uint32_t hcount_191;
    uint32_t vcount_191;

    /* Background scroll registers (0xC808..0xC80B) */
    uint8_t  bg_scrollx[2];
    uint8_t  bg_scrolly[2];

    /* Buffered 86S105 sprite RAM (4 KB, DMA on write to 0xC802) */
    uint8_t  spr_buf[0x1000];

    /* Scanline IRQ scheduler (scanlines 112 and 240) */
    uint32_t scanline;
    uint64_t next_irq_cyc;

    /* Diagnostics */
    uint64_t main_irqs;
    uint64_t spr_dma_count;
    uint64_t snd_latch_writes;
    uint64_t bank_switches;

    /* Attached audio subsystem (cleared during save-state serialization) */
    SidearmsAudio *audio;
} SidearmsHW;

int  sidearms_hw_load_roms(const char *rom_dir);
void sidearms_hw_init(SidearmsHW *hw);
void sidearms_hw_attach(Z80CPU *cpu, SidearmsHW *hw);
void sidearms_hw_step_frame(Z80CPU *cpu, SidearmsHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* SIDEARMS_HW_H */

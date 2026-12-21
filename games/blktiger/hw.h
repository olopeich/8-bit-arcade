#ifndef BLKTIGER_HW_H
#define BLKTIGER_HW_H

#include <stdint.h>

#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Black Tiger timing from MAME src/mame/capcom/blktiger.cpp:766-777:
 *   XTAL = 24 MHz, Z80 = XTAL / 4 = 6.0 MHz
 *   HTOTAL = 384, VTOTAL = 262 -> 59.6374 Hz
 *   100,608 Z80 cycles/frame exact
 */
#define BLKTIGER_CYCLES_PER_LINE  384u
#define BLKTIGER_TOTAL_LINES      262u
#define BLKTIGER_CYCLES_PER_FRAME (BLKTIGER_CYCLES_PER_LINE * BLKTIGER_TOTAL_LINES)

#define BLKTIGER_ROM_BANKS        16u
#define BLKTIGER_ROM_BANK_SIZE    0x4000u
#define BLKTIGER_BGRAM_BANKS      4u
#define BLKTIGER_BGRAM_BANK_SIZE  0x1000u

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

    /* Banking & MCU protection latch */
    uint8_t  rom_bank;
    uint8_t  mcu_latch;

    /* Video registers */
    uint8_t  scroll_bank;
    uint8_t  scroll_x[2];
    uint8_t  scroll_y[2];
    uint8_t  screen_layout;
    uint8_t  chon;
    uint8_t  bgon;
    uint8_t  objon;
    uint8_t  flip_screen;
    uint8_t  video_control;

    /* Paged BG tilemap RAM (4 x 4 KB) & buffered sprite RAM (512 B) */
    uint8_t  scrollram[BLKTIGER_BGRAM_BANKS * BLKTIGER_BGRAM_BANK_SIZE];
    uint8_t  spr_buf[0x0200];

    /* Scanline IRQ scheduler (scanlines 112 and 240) */
    uint32_t scanline;
    uint64_t next_irq_cyc;

    /* Diagnostics */
    uint64_t main_irqs;
    uint64_t spr_dma_count;
    uint64_t snd_latch_writes;
    uint64_t mcu_writes;
    uint64_t bank_switches;

    /* Attached audio subsystem (cleared during save-state serialization) */
    BlktigerAudio *audio;
} BlktigerHW;

int  blktiger_hw_load_roms(const char *rom_dir);
void blktiger_hw_init(BlktigerHW *hw);
void blktiger_hw_attach(Z80CPU *cpu, BlktigerHW *hw);
void blktiger_hw_step_frame(Z80CPU *cpu, BlktigerHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* BLKTIGER_HW_H */

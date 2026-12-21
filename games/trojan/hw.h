#ifndef TROJAN_HW_H
#define TROJAN_HW_H

#include <stdint.h>

#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Trojan timing from MAME src/mame/capcom/lwings.cpp:478-493, 1200-1210:
 *   XTAL = 12 MHz, Z80 = XTAL / 4 = 3.0 MHz, Pixel = XTAL / 2 = 6.0 MHz
 *   HTOTAL = 384, VTOTAL = 282 -> 55.4078014 Hz
 *   192 Z80 cycles/line, 54,144 Z80 cycles/frame exact
 */
#define TROJAN_CYCLES_PER_LINE  192u
#define TROJAN_TOTAL_LINES      282u
#define TROJAN_CYCLES_PER_FRAME (TROJAN_CYCLES_PER_LINE * TROJAN_TOTAL_LINES)

#define TROJAN_ROM_BANKS        4u
#define TROJAN_ROM_BANK_SIZE    0x4000u

typedef struct {
    /* Inputs & DIP switches (active-low) */
    uint8_t  in_service;
    uint8_t  in_p1;
    uint8_t  in_p2;
    uint8_t  dswa;
    uint8_t  dswb;
    uint8_t  coin_prev;
    uint8_t  coin_pulse;

    /* Banking, NMI mask & screen flip */
    uint8_t  rom_bank;
    uint8_t  nmi_mask;
    uint8_t  flip_screen;

    /* Video scroll & BG2 image registers */
    uint8_t  scroll_x[2];
    uint8_t  scroll_y[2];
    uint8_t  bg2_scrollx;
    uint8_t  bg2_image;

    /* Buffered sprite RAM (384 B = 96 sprites, copied from 0xDE00..0xDF7F on VBlank DMA) */
    uint8_t  spr_buf[0x0180];

    /* Scanline scheduler */
    uint32_t scanline;
    uint64_t frame_base;

    /* Diagnostics */
    uint64_t main_irqs;
    uint64_t main_nmis;
    uint64_t spr_dma_count;
    uint64_t snd_latch_writes;
    uint64_t adpcm_latch_writes;
    uint64_t bank_switches;

    /* Attached audio subsystem (cleared during save-state serialization) */
    TrojanAudio *audio;
} TrojanHW;

int  trojan_hw_load_roms(const char *rom_dir);
void trojan_hw_init(TrojanHW *hw);
void trojan_hw_attach(Z80CPU *cpu, TrojanHW *hw);
void trojan_hw_step_frame(Z80CPU *cpu, TrojanHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* TROJAN_HW_H */

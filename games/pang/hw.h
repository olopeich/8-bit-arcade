#ifndef PANG_HW_H
#define PANG_HW_H

#include "cpurt.h"
#include "eeprom93c46.h"
#include "audio.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Pang timing from MAME src/mame/capcom/mitchell.cpp:
 *   XTAL = 16.0 MHz, Z80 = XTAL / 2 = 8.0 MHz
 *   Refresh = 57.42 Hz, 256 scanlines => 139,324 cycles/frame
 *   2 IRQs/frame: scanline 0 (irq_source=0) and scanline 240 (irq_source=1, vblank=1)
 */
#define PANG_CPU_CLOCK_HZ     8000000.0
#define PANG_TARGET_HZ        57.42
#define PANG_CYCLES_PER_FRAME 139324u
#define PANG_SCANLINES        256
#define PANG_VBLANK_LINE      240

#define PANG_ROM_BANKS        8
#define PANG_ROM_BANK_SIZE    0x4000u

typedef struct {
    uint8_t     rom_bank;
    uint8_t     video_bank;
    uint8_t     pal_bank;
    uint8_t     flipscreen;
    uint8_t     oki_bank;
    uint8_t     gfxctrl;
    uint8_t     irq_source;
    uint8_t     in_vblank;

    uint8_t     in0;
    uint8_t     in1;
    uint8_t     in2;
    uint8_t     service_sw;
    uint8_t     coin_prev;
    uint8_t     coin_pulse;
    uint8_t     pad0[2];

    uint8_t     paletteram[0x1000]; /* 2 x 2 KB banked xRGB_444 LE */
    uint8_t     colorram[0x0800];   /* 2 KB tilemap attributes (0xC800..0xCFFF) */
    uint8_t     videoram[0x1000];   /* 4 KB tilemap codes (0xD000..0xDFFF, bank 0) */
    uint8_t     objram[0x1000];     /* 4 KB sprite RAM (0xD000..0xDFFF, bank 1) */

    Eeprom93C46 eeprom;

    /* Diagnostics */
    uint64_t    main_irqs;
    uint64_t    bank_switches;
    uint64_t    ym_writes;
    uint64_t    oki_writes;
    uint64_t    eeprom_ops;

    /* Non-owning pointer (nulled on savestate) */
    PangAudio  *audio;
} PangHW;

int  pang_hw_load_roms(const char *rom_dir);
const uint8_t *pang_hw_fixed_data(void);
void pang_hw_init(PangHW *hw);
void pang_hw_attach(Z80CPU *cpu, PangHW *hw);
void pang_hw_sync_bank(Z80CPU *cpu, const PangHW *hw);
void pang_hw_step_frame(Z80CPU *cpu, PangHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* PANG_HW_H */

#ifndef GUNSMOKE_HW_H
#define GUNSMOKE_HW_H

#include <stdint.h>
#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Gun.Smoke timing (MAME src/mame/capcom/gunsmoke.cpp):
 *   XTAL   = 12.0 MHz
 *   Z80    = XTAL / 4 = 3.0 MHz
 *   PIXEL  = XTAL / 2 = 6.0 MHz
 *   HTOTAL = 384, VTOTAL = 262 -> 192 Z80 cycles/line, 50,304 cycles/frame
 *   Refresh = 6,000,000 / (384 * 262) = 59.63740458 Hz
 *   Sound IRQ = 4x/frame periodic -> every 12,576 Z80 cycles
 */
#define GUNSMOKE_CYCLES_PER_LINE   192u
#define GUNSMOKE_TOTAL_LINES       262u
#define GUNSMOKE_CYCLES_PER_FRAME  (GUNSMOKE_CYCLES_PER_LINE * GUNSMOKE_TOTAL_LINES)
#define GUNSMOKE_SND_IRQ_PERIOD    (GUNSMOKE_CYCLES_PER_FRAME / 4u)
#define GUNSMOKE_VBLANK_LINE       240u

#define GUNSMOKE_ROM_BANKS         4u
#define GUNSMOKE_ROM_BANK_SIZE     0x4000u

typedef struct {
    uint8_t        sys;             /* 0xC000 active-low (bit 3 = VBlank) */
    uint8_t        p1;              /* 0xC001 active-low */
    uint8_t        p2;              /* 0xC002 active-low */
    uint8_t        dsw1;            /* 0xC003 */
    uint8_t        dsw2;            /* 0xC004 */

    uint8_t        control;         /* 0xC804 */
    uint8_t        rom_bank;        /* (control >> 2) & 3 */
    uint8_t        flip_screen;     /* (control & 0x40) != 0 */
    uint8_t        chon;            /* (control & 0x80) != 0 */

    uint8_t        layer;           /* 0xD806 */
    uint8_t        sprite3bank;     /* layer & 0x07 */
    uint8_t        bgon;            /* (layer & 0x10) != 0 */
    uint8_t        objon;           /* (layer & 0x20) != 0 */

    uint8_t        spr_buf[0x1000]; /* Buffered sprite DMA copy (0xF000..0xFFFF) */

    uint8_t        coin_prev;
    uint8_t        coin_pulse;

    uint64_t       next_vblank_cyc;
    uint64_t       next_snd_irq_cyc;

    uint64_t       main_irqs;
    uint64_t       bank_switches;
    uint64_t       spr_dma_count;
    uint64_t       snd_latch_writes;

    GunsmokeAudio *audio;           /* nulled during save-state */
} GunsmokeHW;

int  gunsmoke_hw_load_roms(const char *rom_dir);
void gunsmoke_hw_init(GunsmokeHW *hw);
void gunsmoke_hw_attach(Z80CPU *cpu, GunsmokeHW *hw);
void gunsmoke_hw_step_frame(Z80CPU *cpu, GunsmokeHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* GUNSMOKE_HW_H */

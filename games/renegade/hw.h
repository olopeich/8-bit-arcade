#ifndef RENEGADE_HW_H
#define RENEGADE_HW_H

#include <stdint.h>

#include "config.h"
#include "game_api.h"
#include "m6502rt.h"
#include "taito68705.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Renegade (US, Technos Japan / Taito 1986) hardware state (BSD-3-Clause).
 * Reference specification: MAME src/mame/technos/renegade.cpp.
 *   Main MOS 6502: 12 MHz / 8 = 1.500 MHz
 *   Pixel clock:   12 MHz / 2 = 6.000 MHz, HTOTAL=384, VTOTAL=272 -> 57.444853 Hz
 *   Cycles/frame:  272 * 96 = 26,112 cycles
 *   MCU 68705P5:   12 MHz / 4 = 3.000 MHz (750 kHz internal E-clock = main_cycles / 2)
 */

#define RENEGADE_SCANLINES        272
#define RENEGADE_CYC_PER_LINE     96u
#define RENEGADE_CYCLES_PER_FRAME (RENEGADE_SCANLINES * RENEGADE_CYC_PER_LINE)
#define RENEGADE_TARGET_HZ        (6000000.0 / (384.0 * 272.0))

struct RenegadeAudio;

/* Flat POD snapshot of Taito68705 + M68705 state (no callbacks or ROM). */
typedef struct {
    uint16_t pc, sp;
    uint8_t  a, x, cc;
    uint8_t  irq_line, timer_irq_line, pending_interrupts, in_reset;
    uint8_t  port_input[3], port_latch[3], port_ddr[3];
    uint8_t  tdr, tcr;
    int32_t  prescale;
    uint8_t  timer_mor_mode, timer_divisor, timer_source, timer_pin;
    uint32_t timer_edges;
    uint8_t  pcr;
    uint8_t  ram[0x70];
    uint64_t cycles;

    uint8_t  latch_driven;
    uint8_t  reset_input;
    uint8_t  host_flag;
    uint8_t  mcu_flag;
    uint8_t  host_latch;
    uint8_t  mcu_latch;
    uint8_t  pa_output;
    uint8_t  pb_output;
} RenegadeMcuSave;

typedef struct RenegadeHW {
    const uint8_t        *banks; /* na-5.ic52 (32 KB = 2 x 16 KB) */
    uint8_t               mcu_rom[0x0800];
    Taito68705            mcu;
    struct RenegadeAudio *audio;

    uint8_t  rom_bank;
    uint16_t scrollx;
    uint8_t  flip_screen;
    uint8_t  vblank;

    uint8_t  in0;       /* $3800r: P1 controls + start (active-low) */
    uint8_t  in1;       /* $3801r: P2 controls + coins (active-low) */
    uint8_t  btn3_bits; /* $3802r bits 2..3: P1/P2 Right Attack (active-low) */
    uint8_t  dsw1;      /* $3803r */
    uint8_t  dsw2_diff; /* $3802r bits 0..1 */
    uint8_t  coin_prev;
    uint8_t  coin_pulse;

    /* Diagnostics */
    uint64_t nmi_count;
    uint64_t irq_count;
    uint64_t mcu_reads;
    uint64_t mcu_writes;
    uint64_t sound_cmds;
    uint64_t bank_switches;
} RenegadeHW;

void renegade_hw_init(RenegadeHW *hw);
void renegade_hw_apply_bank(M6502CPU *cpu, RenegadeHW *hw, uint8_t bank);
void renegade_hw_attach(M6502CPU *cpu, RenegadeHW *hw);
void renegade_hw_save_mcu(const Taito68705 *src, RenegadeMcuSave *dst);
void renegade_hw_load_mcu(Taito68705 *dst, const RenegadeMcuSave *src);

#ifdef __cplusplus
}
#endif

#endif /* RENEGADE_HW_H */

#ifndef SHAOLINS_HW_H
#define SHAOLINS_HW_H

#include <stdint.h>
#include "m6809rt.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Shao-lin's Road (Konami GX477) timing from MAME shaolins.cpp:
 *   XTAL = 18.432 MHz, MC6809E = XTAL / 12 = 1.536 MHz
 *   PIXEL = XTAL / 3 = 6.144 MHz, HTOTAL = 384, VTOTAL = 264 -> 60.6060606 Hz
 *   96 MC6809 cycles/line, 25,344 cycles/frame
 */
#define SHAOLINS_CYCLES_PER_LINE  96u
#define SHAOLINS_TOTAL_LINES      264u
#define SHAOLINS_CYCLES_PER_FRAME (SHAOLINS_CYCLES_PER_LINE * SHAOLINS_TOTAL_LINES)

struct ShaolinsAudio;

typedef struct {
    uint8_t  palettebank;
    uint8_t  scroll;
    uint8_t  nmi_enable;
    uint8_t  flip_screen;
    uint8_t  coin_counter[2];
    uint32_t scanline;
    uint64_t next_ev_cyc;
    uint64_t irq_count;
    uint64_t nmi_count;
} ShaolinsHWState;

typedef struct {
    ShaolinsHWState       state;
    uint8_t               system_in;
    uint8_t               p1_in;
    uint8_t               p2_in;
    uint8_t               dsw1;
    uint8_t               dsw2;
    uint8_t               dsw3;
    uint8_t               coin_prev;
    uint8_t               coin_pulse;
    struct ShaolinsAudio *audio;
} ShaolinsHW;

void    shaolins_hw_reset(ShaolinsHW *hw);
void    shaolins_hw_attach(M6809CPU *cpu, ShaolinsHW *hw);
uint8_t shaolins_hw_read(M6809CPU *cpu, uint16_t addr);
void    shaolins_hw_write(M6809CPU *cpu, uint16_t addr, uint8_t val);
void    shaolins_hw_step_frame(M6809CPU *cpu, ShaolinsHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* SHAOLINS_HW_H */

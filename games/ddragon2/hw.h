#ifndef DDRAGON2_HW_H
#define DDRAGON2_HW_H

#include <stdint.h>

#include "m6809rt.h"
#include "cpurt.h"
#include "video.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Double Dragon II timing from MAME ddragon.cpp:90-117, 1066-1103:
 *   MAIN_CLOCK = 12 MHz, PIXEL_CLOCK = 6 MHz, HTOTAL = 384, VTOTAL = 272
 *   HD6309E E-clock = 3.0 MHz (divider 1) => 192 E-cycles/line, 52,224 E-cycles/frame
 *   Sub Z80 clock   = 4.0 MHz (MAIN_CLOCK / 3) => 4:3 ratio with Main CPU
 */
#define DDRAGON2_CYCLES_PER_LINE  192u
#define DDRAGON2_VTOTAL           272
#define DDRAGON2_CYCLES_PER_FRAME (DDRAGON2_CYCLES_PER_LINE * (uint32_t)DDRAGON2_VTOTAL)
#define DDRAGON2_TARGET_HZ        (6000000.0 / (384.0 * 272.0))

typedef struct {
    uint8_t  scrollx_lo;
    uint8_t  scrollx_hi;
    uint8_t  scrolly_lo;
    uint8_t  scrolly_hi;
    uint8_t  flip_screen;
    uint8_t  sub_reset;
    uint8_t  sub_halt;
    uint8_t  sub_nmi_line;
    uint8_t  in_vblank;
    uint8_t  cur_half;
    uint8_t  rom_bank;
    uint8_t  pad0;
    uint16_t cur_scanline;
    uint16_t pad1;
    uint64_t frame_base;

    /* Diagnostics */
    uint32_t nmi_count;
    uint32_t firq_count;
    uint32_t main_irq_count;
    uint32_t sub_nmi_count;
    uint32_t sub_miss_count;
    uint32_t sound_cmd_count;
} Ddragon2HWSave;

typedef struct {
    Z80Pair  af, bc, de, hl;
    Z80Pair  af2, bc2, de2, hl2;
    Z80Pair  ix, iy;
    uint16_t sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted;
    uint8_t  nmi_pending, irq_pending;
    uint16_t irq_vec;
    uint8_t  ei_delay, pad0;
    uint64_t cycles;
    uint8_t  ram[0x0400];       /* Z80 sub RAM: 0xC000..0xC3FF (first 512 B shared comram) */
} Ddragon2SubCpuSave;

struct Ddragon2HW {
    Ddragon2HWSave state;
    Z80CPU         sub_cpu;
    uint8_t        sub_rom[0xC000]; /* 26ae-0.bin (first 48 KB @ 0x0000..0xBFFF) */

    M6809CPU       *main_cpu;
    const uint8_t (*rom_banks)[0x4000]; /* 6 x 16 KB banks at 0x4000..0x7FFF */
    Ddragon2Video  *video;
    Ddragon2Audio  *audio;

    /* Live inputs (active-low except noted) */
    uint8_t p1_in;
    uint8_t p2_in;
    uint8_t extra_in; /* bits 0..2: Service1, Right Attack P1, Right Attack P2 (active-low) */
    uint8_t dsw0;
    uint8_t dsw1;

    /* Overclock state (1..4) */
    uint8_t  overclock;
    uint8_t  in_oc_slice;
    uint64_t oc_slice_base;
};

void ddragon2_hw_init(Ddragon2HW *hw, M6809CPU *main_cpu,
                      const uint8_t (*rom_banks)[0x4000],
                      const uint8_t *sub_rom,
                      Ddragon2Video *video, Ddragon2Audio *audio);
void ddragon2_hw_reset(Ddragon2HW *hw, M6809CPU *main_cpu);
void ddragon2_hw_attach(Ddragon2HW *hw, M6809CPU *main_cpu);
void ddragon2_hw_step_frame(Ddragon2HW *hw, M6809CPU *cpu, uint64_t target_cycles);
void ddragon2_hw_sync_banks_after_load(Ddragon2HW *hw, M6809CPU *cpu);
void ddragon2_hw_save_sub(const Ddragon2HW *hw, Ddragon2SubCpuSave *out);
void ddragon2_hw_load_sub(Ddragon2HW *hw, const Ddragon2SubCpuSave *in);
void ddragon2_hw_set_overclock(Ddragon2HW *hw, int oc);

#ifdef __cplusplus
}
#endif

#endif /* DDRAGON2_HW_H */

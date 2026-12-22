#ifndef DDRAGON_HW_H
#define DDRAGON_HW_H

#include <stdint.h>

#include "m6809rt.h"
#include "m6803rt.h"
#include "video.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact Double Dragon timing from MAME ddragon.cpp:90-117, 937-965:
 *   MAIN_CLOCK = 12 MHz, PIXEL_CLOCK = 6 MHz, HTOTAL = 384, VTOTAL = 272
 *   HD6309E E-clock = 3.0 MHz (divider 1) => 192 E-cycles/line, 52,224 E-cycles/frame
 *   Sub HD63701Y0 E-clock = 1.5 MHz (6 MHz / 4) => exact 1:2 ratio with Main CPU
 */
#define DDRAGON_CYCLES_PER_LINE  192u
#define DDRAGON_VTOTAL           272
#define DDRAGON_CYCLES_PER_FRAME (DDRAGON_CYCLES_PER_LINE * (uint32_t)DDRAGON_VTOTAL)
#define DDRAGON_TARGET_HZ        (6000000.0 / (384.0 * 272.0))

typedef struct {
    uint8_t  comram[0x200];     /* 0x2000..0x21FF shared Main<->Sub */
    uint8_t  scrollx_lo;
    uint8_t  scrollx_hi;
    uint8_t  scrolly_lo;
    uint8_t  scrolly_hi;
    uint8_t  flip_screen;
    uint8_t  sub_reset;
    uint8_t  sub_halt;
    uint8_t  sub_port6_prev;
    uint8_t  sub_p6_ddr;
    uint8_t  sub_p6_data;
    uint8_t  in_vblank;
    uint8_t  cur_half;
    uint8_t  rom_bank;
    uint16_t cur_scanline;
    uint16_t pad0;
    uint64_t frame_base;

    /* Diagnostics */
    uint32_t nmi_count;
    uint32_t firq_count;
    uint32_t main_irq_count;
    uint32_t sub_nmi_count;
    uint32_t sub_miss_count;
    uint32_t sound_cmd_count;
} DdragonHWSave;

typedef struct {
    uint8_t  a;
    uint8_t  b;
    uint8_t  cc;
    uint8_t  wai;
    uint16_t x;
    uint16_t s;
    uint16_t pc;
    uint8_t  nmi_line;
    uint8_t  nmi_pending;
    uint8_t  irq_line;
    uint8_t  cli_delay;
    uint8_t  stop;
    uint8_t  pad0[3];
    uint64_t cycles;
    uint8_t  sub_ram[256];      /* HD63701Y0 internal RAM: 0x0040..0x013F */
} DdragonSubCpuSave;

struct DdragonHW {
    DdragonHWSave state;
    M6803CPU      sub_cpu;
    uint8_t       sub_ram[256];
    uint8_t       sub_rom[0x4000]; /* 21jm-0.ic55 (mapped at 0xC000..0xFFFF) */

    M6809CPU       *main_cpu;
    const uint8_t (*rom_banks)[0x4000]; /* 6 x 16 KB banks at 0x4000..0x7FFF */
    DdragonVideo   *video;
    DdragonAudio   *audio;

    /* Live inputs (active-low except noted) */
    uint8_t p1_in;
    uint8_t p2_in;
    uint8_t extra_in; /* bits 0..2: Service1, Kick P1, Kick P2 (active-low) */
    uint8_t dsw0;
    uint8_t dsw1;

    /* Overclock state (1..4) */
    uint8_t  overclock;
    uint8_t  in_oc_slice;
    uint64_t oc_slice_base;
};

void ddragon_hw_init(DdragonHW *hw, M6809CPU *main_cpu,
                     const uint8_t (*rom_banks)[0x4000],
                     const uint8_t *sub_rom,
                     DdragonVideo *video, DdragonAudio *audio);
void ddragon_hw_reset(DdragonHW *hw, M6809CPU *main_cpu);
void ddragon_hw_attach(DdragonHW *hw, M6809CPU *main_cpu);
void ddragon_hw_step_frame(DdragonHW *hw, M6809CPU *cpu, uint64_t target_cycles);
void ddragon_hw_sync_banks_after_load(DdragonHW *hw, M6809CPU *cpu);
void ddragon_hw_save_sub(const DdragonHW *hw, DdragonSubCpuSave *out);
void ddragon_hw_load_sub(DdragonHW *hw, const DdragonSubCpuSave *in);
void ddragon_hw_set_overclock(DdragonHW *hw, int oc);

#ifdef __cplusplus
}
#endif

#endif /* DDRAGON_HW_H */

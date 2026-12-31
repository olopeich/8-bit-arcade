#ifndef BUBLBOBL_HW_H
#define BUBLBOBL_HW_H

#include "cpurt.h"
#include "audio.h"
#include "mcu.h"

#include <stdint.h>

typedef struct {
    Z80CPU        sub_cpu;
    BublboblMCU   mcu;
    BublboblAudio audio;

    uint8_t  main_fixed[0x8000];      /* a78-06-1.51 */
    uint8_t  main_banks[4][0x4000];   /* a78-05-1.52 (4 x 16 KB) */
    uint8_t  sub_rom[0x8000];         /* a78-08.37 */

    /* Shared RAM regions */
    uint8_t  share1[0x1800];          /* 0xE000..0xF7FF (maincpu <-> subcpu) */
    uint8_t  paletteram[0x0200];      /* 0xF800..0xF9FF (256 x RGBx_444 BE) */
    uint8_t  mcu_sharedram[0x0400];   /* 0xFC00..0xFFFF (maincpu <-> mcu) */
    uint32_t palette[256];            /* ARGB8888 cached palette */

    /* Control latches */
    uint8_t  bank_reg;
    uint8_t  sub_in_reset;
    uint8_t  video_enable;
    uint8_t  flip_screen;

    /* Live inputs */
    uint8_t  in0;
    uint8_t  dsw0;
    uint8_t  dsw1;
    uint8_t  in1;
    uint8_t  in2;

    /* Diagnostics */
    uint64_t sub_nmis;
    uint64_t sub_irqs;
    uint64_t sub_missing;
    uint64_t main_irqs;
    uint64_t bank_writes;

    Z80CPU  *main_cpu;
} BublboblHW;

int  bublbobl_hw_load_roms(BublboblHW *hw, const char *rom_dir);
void bublbobl_hw_attach(BublboblHW *hw, Z80CPU *main_cpu);
void bublbobl_hw_reset(BublboblHW *hw, Z80CPU *main_cpu);
void bublbobl_hw_refresh_main_irq_vec(BublboblHW *hw, Z80CPU *main_cpu);
void bublbobl_hw_update_palette(BublboblHW *hw);

#endif /* BUBLBOBL_HW_H */

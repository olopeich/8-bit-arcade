#ifndef HUNCHBAK_HW_H
#define HUNCHBAK_HW_H

#include <stdint.h>

#include "config.h"
#include "game_api.h"
#include "s2636.h"
#include "s2650rt.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Century CVS hardware state for Hunchback (set 1) (BSD-3-Clause).
 * Reference specification: MAME src/mame/misc/cvs.cpp.
 */

#define HUNCHBAK_MAIN_CLOCK_HZ   (14318181.0 / 8.0)   /* 1,789,772.625 Hz */
#define HUNCHBAK_SND_CLOCK_HZ    (14318181.0 / 16.0)  /*   894,886.3125 Hz */
#define HUNCHBAK_FPS             50.0
#define HUNCHBAK_CYC_PER_FRAME   35795u               /* round(1789772.625 / 50) */
#define HUNCHBAK_VBLANK_CYC      4474u                /* 2500 us @ 1.78977 MHz */

typedef struct {
    /* ROM buffers (loaded once by hunchbak_load_roms) */
    uint8_t main_rom[0x8000];
    uint8_t audio_rom[0x1000];
    uint8_t speech_rom[0x0800];
    uint8_t speech_data[0x0800];
    uint8_t tiles_rom[0x1800];
    uint8_t color_prom[0x0800];
    uint8_t prom2[0x0020];

    /* CVS RAM & devices */
    uint8_t sys_ram[0x0400];
    uint8_t video_ram[0x0400];
    uint8_t color_ram[0x0400];
    uint8_t bullet_ram[0x0100];
    uint8_t palette_ram[0x10];
    uint8_t char_ram[3 * 0x0800];
    S2636   s2636[3];

    /* Banking & video registers */
    uint8_t  flag_bank;
    uint8_t  char_bank_mode;
    uint16_t char_ram_page_start;
    uint8_t  scroll_reg;
    uint8_t  collision;
    uint8_t  video_fx;
    uint8_t  stars_on;
    uint16_t stars_scroll;
    uint8_t  in_vblank;

    /* Active-LOW input ports + DIP switches */
    uint8_t in0;
    uint8_t in1;
    uint8_t in2;
    uint8_t in3;
    uint8_t dsw2;
    uint8_t dsw3;

    /* Diagnostics */
    uint64_t irq_count;
    uint64_t audio_cmds;
    uint64_t collision_reads;
} HunchbakHW;

int  hunchbak_load_roms(HunchbakHW *hw, const char *rom_dir);
void hunchbak_hw_reset(HunchbakHW *hw, S2650CPU *cpu, const DkongConfig *cfg,
                       const char *missing_path);
void hunchbak_hw_rebind(HunchbakHW *hw, S2650CPU *cpu, const char *missing_path);
void hunchbak_hw_set_inputs(HunchbakHW *hw, const GameInputs *in);
void hunchbak_hw_apply_config(HunchbakHW *hw, const DkongConfig *cfg);

#ifdef __cplusplus
}
#endif

#endif /* HUNCHBAK_HW_H */

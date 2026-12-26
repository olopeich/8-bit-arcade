#ifndef CHPLFTB_HW_H
#define CHPLFTB_HW_H

#include <stdint.h>

#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

struct ChplftbVideo;

#define CHPLFTB_ROM_BANKS     4
#define CHPLFTB_ROM_BANK_SIZE 0x4000u
#define CHPLFTB_VRAM_SIZE     0x4000u /* 16 KB = 8 x 2 KB tilemap pages */

/* Sega System 2 (sys2row) hardware state for Choplifter (unprotected).
 * Note: pointers (audio, video) are cleared/rebound on save/load state.
 */
typedef struct ChplftbHW {
    /* Active-LOW input ports */
    uint8_t  p1;
    uint8_t  p2;
    uint8_t  system_in;
    uint8_t  swa;        /* Choplifter DIPs (swapped vs System 1) */
    uint8_t  swb;        /* Choplifter Coin A/B */

    /* Intel 8255 PPI (ports 0x14..0x17) & banking */
    uint8_t  ppi_ctrl;
    uint8_t  ppi_port_a; /* sound latch output */
    uint8_t  ppi_port_b; /* video_mode + ROM bank (bits 2-3) */
    uint8_t  ppi_port_c; /* raw Port C output latch */
    uint8_t  ppi_obfa;   /* Mode 2 /OBFA status read on PC7 */
    uint8_t  video_mode; /* bit 4 = blank screen, bit 7 = flip screen */
    uint8_t  rom_bank;   /* 0..3 mapped at 0x8000..0xBFFF */
    uint8_t  vram_bank;  /* (vram_bank >> 1) & 3 selects 4 KB window */
    uint8_t  sound_mute; /* post-XOR bit 0 of Port C */

    /* Banked 16 KB VRAM (mapped 4 KB at 0xE000..0xEFFF) */
    uint8_t  vram[CHPLFTB_VRAM_SIZE];

    /* Hardware collision RAM (0xF000..0xFFFF) */
    uint8_t  mix_collide[64];
    uint8_t  mix_collide_summary;
    uint8_t  sprite_collide[1024];
    uint8_t  sprite_collide_summary;

    /* Per-frame scanline tracking for accurate collision sync */
    uint64_t frame_start_cyc;
    int      last_rendered_line;

    /* Diagnostics */
    uint64_t vblank_irqs;
    uint64_t ppi_sound_writes;
    uint64_t bank_switches;
    uint64_t mix_coll_reads;
    uint64_t spr_coll_reads;
    uint64_t ram_exec_hits;

    /* Non-owning links */
    ChplftbAudio        *audio;
    struct ChplftbVideo *video;
} ChplftbHW;

int  chplftb_hw_load_roms(const char *rom_dir);
void chplftb_hw_init(ChplftbHW *hw);
void chplftb_hw_attach(Z80CPU *cpu, ChplftbHW *hw);
void chplftb_hw_run_frame(Z80CPU *cpu, ChplftbHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* CHPLFTB_HW_H */

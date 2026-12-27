#ifndef BOMBJACK_HW_H
#define BOMBJACK_HW_H

#include <stdint.h>

#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Tehkan Bomb Jack (1984) hardware state.
 * Note: pointers (audio) are cleared/rebound on save/load state.
 */
typedef struct BombjackHW {
    /* Active-HIGH input ports */
    uint8_t  p1;
    uint8_t  p2;
    uint8_t  system_in;
    uint8_t  sw1;
    uint8_t  sw2;

    /* Video & interrupt control */
    uint8_t  spriteram[0x80];
    uint8_t  spritectrl[2];
    uint8_t  paletteram[0x100];
    uint8_t  bg_image;
    uint8_t  flip;
    uint8_t  nmi_on;
    uint8_t  watchdog_en;

    /* Diagnostics */
    uint64_t vblank_nmis;
    uint64_t snd_latch_writes;

    /* Non-owning link */
    BombjackAudio *audio;
} BombjackHW;

void bombjack_hw_init(BombjackHW *hw);
void bombjack_hw_attach(Z80CPU *cpu, BombjackHW *hw);
void bombjack_hw_run_frame(Z80CPU *cpu, BombjackHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* BOMBJACK_HW_H */

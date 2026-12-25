#ifndef WBOY_HW_H
#define WBOY_HW_H

#include <stdint.h>

#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

struct WboyVideo;

/* Sega System 1 (sys1pio) hardware state for Wonder Boy (set 1, 315-5177).
 * Note: pointers (audio, video) are cleared/rebound on save/load state.
 */
typedef struct WboyHW {
    /* Active-LOW input ports */
    uint8_t  p1;
    uint8_t  p2;
    uint8_t  system_in;
    uint8_t  swa;
    uint8_t  swb;

    /* Z80 PIO & video control */
    uint8_t  video_mode;   /* bit 4 = blank screen, bit 7 = flip screen */
    uint8_t  pio_port_a;   /* sound latch output */
    uint8_t  pio_port_b;   /* video_mode output */
    uint8_t  pio_ctrl_a;
    uint8_t  pio_ctrl_b;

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
    uint64_t pio_sound_writes;
    uint64_t mix_coll_reads;
    uint64_t spr_coll_reads;

    /* Non-owning links */
    WboyAudio        *audio;
    struct WboyVideo *video;
} WboyHW;

void wboy_hw_init(WboyHW *hw);
void wboy_hw_attach(Z80CPU *cpu, WboyHW *hw);
void wboy_hw_run_frame(Z80CPU *cpu, WboyHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* WBOY_HW_H */

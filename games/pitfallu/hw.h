#ifndef PITFALLU_HW_H
#define PITFALLU_HW_H

#include <stdint.h>

#include "cpurt.h"
#include "audio.h"

#ifdef __cplusplus
extern "C" {
#endif

struct PitfalluVideo;

/* Sega System 1 (sys1pio) hardware state for Pitfall II (not encrypted).
 * Note: pointers (audio, video) are cleared/rebound on save/load state.
 */
typedef struct PitfalluHW {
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
    PitfalluAudio        *audio;
    struct PitfalluVideo *video;
} PitfalluHW;

void pitfallu_hw_init(PitfalluHW *hw);
void pitfallu_hw_attach(Z80CPU *cpu, PitfalluHW *hw);
void pitfallu_hw_run_frame(Z80CPU *cpu, PitfalluHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* PITFALLU_HW_H */

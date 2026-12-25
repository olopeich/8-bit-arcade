#ifndef RALLYX_HW_H
#define RALLYX_HW_H

#include <stdint.h>
#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

struct RallyxAudio;

typedef struct {
    uint8_t  radarattr[16];    /* 0xA000..0xA00F write-only */
    uint8_t  scrollx;          /* 0xA130 */
    uint8_t  scrolly;          /* 0xA140 */
    uint8_t  irq_mask;         /* 0xA181 bit 0 */
    uint8_t  irq_vector_byte;  /* Z80 OUT (0), val */
    uint8_t  flip_screen;      /* 0xA183 bit 0 */
    uint8_t  sound_on;         /* 0xA182 bit 0 (unused for gating, matches MAME) */
    uint8_t  led[2];           /* 0xA184..0xA185 */
    uint8_t  coin_lockout;     /* 0xA186 */
    uint8_t  coin_counter;     /* 0xA187 */
    uint64_t irq_count;
    uint64_t wsg_writes;
    uint64_t bang_writes;
} RallyxHWState;

typedef struct {
    RallyxHWState       state;
    uint8_t             p1_in;
    uint8_t             p2_in;
    uint8_t             dsw;
    struct RallyxAudio *audio;
} RallyxHW;

void rallyx_hw_reset(RallyxHW *hw);
void rallyx_hw_attach(Z80CPU *cpu, RallyxHW *hw);
void rallyx_hw_on_vblank(Z80CPU *cpu, RallyxHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* RALLYX_HW_H */

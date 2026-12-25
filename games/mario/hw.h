#ifndef MARIO_HW_H
#define MARIO_HW_H

#include <stdint.h>
#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MarioAudio;

/* Zilog Z80-DMA state subset for Mario Bros. sprite transfers */
typedef struct {
    uint8_t  state;        /* 0=idle/base, 1=wr0_ext, 2=wr1_tim, 3=wr2_tim, 4=wr3_ext, 5=wr4_ext */
    uint8_t  ext_mask;
    uint8_t  ext_reg;
    uint16_t port_a_addr;
    uint16_t port_b_addr;
    uint16_t block_len;
    int8_t   port_a_step;  /* +1, -1, or 0 */
    int8_t   port_b_step;  /* +1, -1, or 0 */
    uint8_t  dir_a_to_b;   /* 1 = A->B, 0 = B->A */
    uint8_t  enabled;
    uint8_t  rdy_line;
    uint8_t  rdy_active_hi;
} MarioZ80DMA;

typedef struct {
    uint8_t     gfx_bank;
    uint8_t     flip_screen;
    uint8_t     palette_bank;
    uint8_t     nmi_mask;
    uint8_t     scroll;
    uint8_t     latch[8];
    MarioZ80DMA dma;
    uint64_t    nmi_count;
    uint64_t    dma_count;
} MarioHWState;

typedef struct {
    MarioHWState       state;
    uint8_t            in0;
    uint8_t            in1;
    uint8_t            dsw;
    struct MarioAudio *audio;
} MarioHW;

void mario_hw_reset(MarioHW *hw);
void mario_hw_attach(Z80CPU *cpu, MarioHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* MARIO_HW_H */

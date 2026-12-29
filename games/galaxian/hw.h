#ifndef GALAXIAN_HW_H
#define GALAXIAN_HW_H

#include <stdint.h>
#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

struct GalaxianAudio;

typedef struct GalaxianHW {
    uint8_t in0;        /* 0x6000 (active-HIGH) */
    uint8_t in1;        /* 0x6800 (active-HIGH) */
    uint8_t in2;        /* 0x7000 (active-HIGH) */
    uint8_t dsw_in0;    /* Cabinet bit (0x20) */
    uint8_t dsw_in1;    /* Coinage bits (0xC0) */
    uint8_t dsw_in2;    /* Bonus (0x03) + Lives (0x04) */

    uint8_t nmi_enable;
    uint8_t stars_enable;
    uint8_t flip_x;
    uint8_t flip_y;

    uint8_t coin_prev;
    uint8_t coin_pulse;

    struct GalaxianAudio *audio;

    uint64_t nmi_count;
    uint64_t mmio_writes;
} GalaxianHW;

void galaxian_hw_init(GalaxianHW *hw);
void galaxian_hw_attach(Z80CPU *cpu, GalaxianHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* GALAXIAN_HW_H */

#ifndef MOONCRST_HW_H
#define MOONCRST_HW_H

#include <stddef.h>
#include <stdint.h>
#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MooncrstAudio;

typedef struct MooncrstHW {
    uint8_t in0;        /* 0xA000 (active-HIGH) */
    uint8_t in1;        /* 0xA800 (active-HIGH) */
    uint8_t in2;        /* 0xB000 (active-HIGH) */
    uint8_t dsw_in0;    /* Cabinet bit (0x20) */
    uint8_t dsw_in1;    /* Bonus (0x40) + Language (0x80, 1=English) */
    uint8_t dsw_in2;    /* Coin A (0x03) + Coin B (0x0C) */

    uint8_t gfxbank[3]; /* 0xA000..0xA002 */
    uint8_t nmi_enable;
    uint8_t stars_enable;
    uint8_t flip_x;
    uint8_t flip_y;

    uint8_t coin_prev;
    uint8_t coin_pulse;

    struct MooncrstAudio *audio;

    uint64_t nmi_count;
    uint64_t mmio_writes;
} MooncrstHW;

void mooncrst_decrypt_rom(uint8_t *buf, size_t len);
void mooncrst_hw_init(MooncrstHW *hw);
void mooncrst_hw_attach(Z80CPU *cpu, MooncrstHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* MOONCRST_HW_H */

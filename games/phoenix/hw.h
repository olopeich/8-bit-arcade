#ifndef PHOENIX_HW_H
#define PHOENIX_HW_H

#include <stdint.h>
#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

struct PhoenixAudio;

typedef struct {
    uint8_t  vram_pages[2][0x1000];
    uint8_t  vram_pg_index;
    uint8_t  palette_bank;
    uint8_t  scrollx;
    uint8_t  cocktail_mode;
    uint64_t vblank_polls;
} PhoenixHWState;

typedef struct {
    PhoenixHWState       state;
    uint8_t              in0_low;
    uint8_t              ctrl_p1;
    uint8_t              ctrl_p2;
    uint8_t              dsw0_low;
    uint8_t              cabinet_cocktail;
    struct PhoenixAudio *audio;
} PhoenixHW;

void phoenix_hw_reset(PhoenixHW *hw);
void phoenix_hw_attach(Z80CPU *cpu, PhoenixHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* PHOENIX_HW_H */

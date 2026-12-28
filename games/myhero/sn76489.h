#ifndef PITFALLU_SN76489_H
#define PITFALLU_SN76489_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Texas Instruments SN76489A PSG state (POD for save-states).
 * Pitfall II (Sega System 1) uses two SN76489A chips:
 *   sn1: SOUND_CLOCK / 4 = 2.000 MHz (1 internal tick = 32 Z80 cycles @ 4 MHz)
 *   sn2: SOUND_CLOCK / 2 = 4.000 MHz (1 internal tick = 16 Z80 cycles @ 4 MHz)
 */
typedef struct {
    uint16_t regs[8];
    uint8_t  last_reg;
    int32_t  period[4];
    int32_t  count[4];
    uint8_t  output[4];
    uint32_t rng;
    uint64_t writes;
} Sn76489State;

typedef struct {
    Sn76489State st;
    int32_t      vol_table[16];
} Sn76489;

void    sn76489_init(Sn76489 *s);
void    sn76489_reset(Sn76489 *s);
void    sn76489_write(Sn76489 *s, uint8_t data);
int32_t sn76489_step(Sn76489 *s);

#ifdef __cplusplus
}
#endif

#endif /* PITFALLU_SN76489_H */

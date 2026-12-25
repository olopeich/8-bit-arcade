#ifndef DORUNRUN_SN76489_H
#define DORUNRUN_SN76489_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Texas Instruments SN76489A PSG state (POD for save-states).
 * Clock on Do! Run Run: 4.000 MHz (1 tick = 16 Z80 cycles -> 250,000 Hz).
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

#endif /* DORUNRUN_SN76489_H */

#ifndef ARCADE_TAITO68705_H
#define ARCADE_TAITO68705_H

#include <stdint.h>
#include "m68705.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Standard Taito / Technos MC68705P5 MCU semaphore interface
 * (matches TAITO68705_MCU wiring used by Xain'd Sleena).
 */
typedef struct {
    M68705  mcu;
    uint8_t latch_driven;
    uint8_t reset_input;
    uint8_t host_flag;
    uint8_t mcu_flag;
    uint8_t host_latch;
    uint8_t mcu_latch;
    uint8_t pa_output;
    uint8_t pb_output;
} Taito68705;

void    taito68705_init(Taito68705 *t, const uint8_t rom[0x800]);
void    taito68705_reset(Taito68705 *t);
void    taito68705_reset_w(Taito68705 *t, int asserted);
uint8_t taito68705_data_r(Taito68705 *t);
void    taito68705_data_w(Taito68705 *t, uint8_t data);
int     taito68705_host_semaphore_r(const Taito68705 *t);
int     taito68705_mcu_semaphore_r(const Taito68705 *t);
void    taito68705_run(Taito68705 *t, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* ARCADE_TAITO68705_H */

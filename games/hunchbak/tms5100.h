#ifndef HUNCHBAK_TMS5100_H
#define HUNCHBAK_TMS5100_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Texas Instruments TMS5100 (TMC0281A) LPC-10 speech synthesizer (BSD-3-Clause).
 * Reference specification: MAME src/devices/sound/tms5110.cpp & tms5110r.hxx.
 */

typedef int (*Tms5100ReadBitCb)(void *ctx);

typedef struct {
    uint8_t  pdc;
    uint8_t  ctl_pins;
    uint8_t  ctl_state;
    uint8_t  spen;
    uint8_t  talk;
    uint8_t  talkd;
    uint8_t  next_is_address;
    uint8_t  schedule_dummy_read;
    uint16_t vsm_addr;
    uint8_t  addr_bit;
    uint8_t  ctl_buffer;

    uint8_t  olde;
    uint8_t  oldp;
    uint8_t  zpar;
    uint8_t  uv_zpar;
    uint8_t  inhibit;
    uint8_t  pitch_zero;

    uint8_t  new_energy_idx;
    uint8_t  new_pitch_idx;
    uint8_t  new_k_idx[10];

    int32_t  current_energy;
    int32_t  previous_energy;
    int32_t  current_pitch;
    int32_t  current_k[10];

    uint8_t  subcycle;
    uint8_t  subc_reload;
    uint8_t  pc;
    uint8_t  ip;
    uint16_t pitch_count;
    uint16_t rng;
    int8_t   excitation;

    int32_t  u[11];
    int32_t  x[10];

    uint64_t speak_triggers;
    uint64_t active_samples;

    /* Callback re-attached on reset / state restore */
    Tms5100ReadBitCb read_bit;
    void            *read_ctx;
} TMS5100;

void    tms5100_init(TMS5100 *t, Tms5100ReadBitCb read_bit, void *ctx);
void    tms5100_reset(TMS5100 *t);
void    tms5100_ctl_w(TMS5100 *t, uint8_t data);
uint8_t tms5100_ctl_r(const TMS5100 *t);
void    tms5100_pdc_w(TMS5100 *t, int state);
int     tms5100_talk_status(const TMS5100 *t);
int16_t tms5100_step_sample(TMS5100 *t);

#ifdef __cplusplus
}
#endif

#endif /* HUNCHBAK_TMS5100_H */

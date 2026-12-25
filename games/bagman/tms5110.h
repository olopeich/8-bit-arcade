#ifndef BAGMAN_TMS5110_H
#define BAGMAN_TMS5110_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Texas Instruments TMS5110A + TMSPROM speech synthesizer (BSD-3-Clause).
 *
 * Models the pitch-excited LPC-10 voice synthesis processor and the Bagman
 * 32-byte control PROM (r6.bin) + dual 4 KB speech ROMs (r9_b11.bin, t9_b12.bin).
 */

typedef struct {
    /* Control & bus state */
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

    /* Frame state flags */
    uint8_t  olde;
    uint8_t  oldp;
    uint8_t  zpar;
    uint8_t  uv_zpar;
    uint8_t  inhibit;
    uint8_t  pitch_zero;

    /* Frame parameter indices */
    uint8_t  new_energy_idx;
    uint8_t  new_pitch_idx;
    uint8_t  new_k_idx[10];

    /* Current interpolated filter parameters */
    int32_t  current_energy;
    int32_t  previous_energy;
    int32_t  current_pitch;
    int32_t  current_k[10];

    /* Timing & excitation */
    uint8_t  subcycle;
    uint8_t  subc_reload;
    uint8_t  pc;
    uint8_t  ip;
    uint16_t pitch_count;
    uint16_t rng;
    int8_t   excitation;

    /* 10-pole lattice filter state */
    int32_t  u[11];
    int32_t  x[10];

    /* TMSPROM state machine (r6.bin) */
    uint16_t prom_rom_addr;
    uint16_t prom_base_addr;
    uint8_t  prom_bit;
    uint8_t  prom_enable;
    uint8_t  prom_cnt;
    uint8_t  prom_m0;

    /* Diagnostics */
    uint64_t speak_triggers;
    uint64_t active_samples;

    /* External ROM pointers (not serialized in save states; re-attached on restore) */
    const uint8_t *ctrl_prom;   /* 32 bytes (r6.bin) */
    const uint8_t *speech_rom;  /* 0x2000 bytes (r9_b11.bin + t9_b12.bin) */
    uint16_t       rom_mask;    /* 0x0FFF for 4 KB individual speech ROMs */
} TMS5110A;

void    tms5110_init(TMS5110A *t, const uint8_t *ctrl_prom, const uint8_t *speech_rom);
void    tms5110_reset(TMS5110A *t);
void    tms5110_ctl_w(TMS5110A *t, uint8_t data);
void    tms5110_pdc_w(TMS5110A *t, int state);
int     tms5110_talk_status(const TMS5110A *t);
int16_t tms5110_step_sample(TMS5110A *t);

/* TMSPROM interface matching Bagman's 74LS259 latch @ 0xA800-0xA805 */
void    tmsprom_tick(TMS5110A *t);
void    tmsprom_bit_w(TMS5110A *t, uint8_t bit);
void    tmsprom_enable_w(TMS5110A *t, int state);
void    tmsprom_rom_csq_w(TMS5110A *t, int chip, int state);

#ifdef __cplusplus
}
#endif

#endif /* BAGMAN_TMS5110_H */

#ifndef HUNCHBAK_AUDIO_H
#define HUNCHBAK_AUDIO_H

#include <stddef.h>
#include <stdint.h>

#include "s2650rt.h"
#include "tms5100.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HUNCHBAK_AUDIO_RATE    44100
#define HUNCHBAK_AUDIO_MAX_BUF 4096

typedef struct {
    S2650CPU audio_cpu;
    S2650CPU speech_cpu;
    TMS5100  tms;

    const uint8_t *speech_data; /* 2 KB (8a.sp1), attached on init/restore */

    uint8_t  audio_command;
    uint8_t  dac8;
    uint8_t  dac4_bits[4];
    uint8_t  sh_trig[4];

    /* Speech interface state */
    uint16_t speech_rom_bit_addr;
    uint8_t  tms_ctl_bits[3];

    /* Beep oscillators (MAME approximation for discrete 8038/triggers) */
    double   beep_phase[3];
    uint8_t  beep_out[3];

    /* Clock & sample synchronization */
    uint64_t last_main_cyc;
    double   snd_sample_pos;
    double   tms_accum;
    int16_t  last_tms_sample;

    /* Output filtering (1-pole LPF + DC blocker) */
    float    lp_state;
    float    hp_prev_x;
    float    hp_prev_y;

    /* Output buffering */
    int      muted;
    double   speed_ratio;
    double   drc_ratio;
    int16_t  pcm_buf[HUNCHBAK_AUDIO_MAX_BUF * 2];
    int      pcm_count;

    /* Diagnostics */
    uint64_t audio_irqs;
    uint64_t dac8_writes;
    uint64_t dac4_writes;
    uint64_t trig_writes;
    uint64_t speech_cmds;
    uint64_t samples_generated;
    int16_t  peak_sample;
} HunchbakAudio;

void   hunchbak_audio_bind(HunchbakAudio *a);
void   hunchbak_audio_reset(HunchbakAudio *a, const uint8_t *audio_rom,
                            const uint8_t *speech_rom, const uint8_t *speech_data);
void   hunchbak_audio_command_w(uint64_t main_cycles, uint8_t data);
void   hunchbak_audio_catchup(uint64_t main_cycles);
int    hunchbak_audio_open(void);
void   hunchbak_audio_close(void);
void   hunchbak_audio_set_muted(int muted);
int    hunchbak_audio_is_muted(void);
void   hunchbak_audio_clear_buffers(void);
void   hunchbak_audio_submit(void);
void   hunchbak_audio_set_speed(double speed_ratio);

size_t hunchbak_audio_state_size(void);
int    hunchbak_audio_save_state(const HunchbakAudio *a, void *dst, size_t cap);
int    hunchbak_audio_load_state(HunchbakAudio *a, const uint8_t *audio_rom,
                                 const uint8_t *speech_rom, const uint8_t *speech_data,
                                 const void *src, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* HUNCHBAK_AUDIO_H */

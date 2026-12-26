#ifndef SPLATTER_AUDIO_H
#define SPLATTER_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "cus30.h"
#include "m6809rt.h"
#include "ym2151.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SPLATTER_AUDIO_RATE      44100
#define SPLATTER_WAVEOUT_BUFS    8
#define SPLATTER_WAVEOUT_SAMPLES 768
#define SPLATTER_AUDIO_MAX_BUF   4096

typedef struct {
    Ym2151   ym;
    Cus30    cus30;
    uint8_t  dac[2];
    uint8_t  dac_gain[2];
    float    dac_z1;
    float    dac_z2;
    float    hp_x_l;
    float    hp_y_l;
    float    hp_x_r;
    float    hp_y_r;
    uint64_t last_cpu_cyc;
    double   sample_accum;
} SplatterAudioSave;

typedef struct {
    Ym2151    ym;
    Cus30     cus30;
    uint8_t   dac[2];
    uint8_t   dac_gain[2];

    /* 2-pole Butterworth LPF (fc = 3.3 kHz, -12 dB/oct) for mixed dual DACs */
    float     lpf_b0, lpf_b1, lpf_b2, lpf_a1, lpf_a2;
    float     dac_z1, dac_z2;

    /* 1st-order DC-blocking HPF per channel */
    float     hp_x_l, hp_y_l, hp_x_r, hp_y_r;

    /* Resampling & DRC */
    uint64_t  last_cpu_cyc;
    double    sample_accum;
    double    drc_ratio;
    double    speed_ratio;

    /* Sound MC6809 pointer for YM2151 FIRQ line */
    M6809CPU *audiocpu;
    uint8_t   prev_firq;

    /* Diagnostics */
    uint64_t  samples_generated;
    uint64_t  dac_writes;
    uint64_t  ym_firqs;
    int16_t   peak_sample;

    /* Output buffer & WinMM waveOut state */
    int16_t   pcm_buf[SPLATTER_AUDIO_MAX_BUF * 2];
    int       pcm_count;
    int       muted;

#ifdef _WIN32
    HWAVEOUT  hwo;
    WAVEHDR   whdr[SPLATTER_WAVEOUT_BUFS];
    int16_t   wbuf[SPLATTER_WAVEOUT_BUFS][SPLATTER_WAVEOUT_SAMPLES * 2];
    int       wpos;
    int       waveout_open;
#endif
} SplatterAudio;

void    splatter_audio_init(SplatterAudio *a);
void    splatter_audio_attach_cpu(SplatterAudio *a, M6809CPU *audiocpu);
void    splatter_audio_reset(SplatterAudio *a);
void    splatter_audio_shutdown(SplatterAudio *a);

int     splatter_audio_open_waveout(SplatterAudio *a);
void    splatter_audio_close_waveout(SplatterAudio *a);
void    splatter_audio_clear_buffers(SplatterAudio *a);
void    splatter_audio_submit(SplatterAudio *a);
void    splatter_audio_set_muted(SplatterAudio *a, int muted);
void    splatter_audio_set_speed(SplatterAudio *a, double speed_ratio);

void    splatter_audio_catchup(SplatterAudio *a, uint64_t cpu_cycles);

uint8_t splatter_audio_ym_r(SplatterAudio *a, uint64_t cyc, uint16_t addr);
void    splatter_audio_ym_w(SplatterAudio *a, uint64_t cyc, uint16_t addr, uint8_t val);

uint8_t splatter_audio_cus30_r(SplatterAudio *a, uint64_t cyc, uint16_t off);
void    splatter_audio_cus30_w(SplatterAudio *a, uint64_t cyc, uint16_t off, uint8_t val);

void    splatter_audio_dac_w(SplatterAudio *a, uint64_t cyc, int ch, uint8_t val);
void    splatter_audio_dac_gain_w(SplatterAudio *a, uint64_t cyc, uint8_t val);

void    splatter_audio_get_save(const SplatterAudio *a, SplatterAudioSave *out);
void    splatter_audio_set_save(SplatterAudio *a, const SplatterAudioSave *in);

#ifdef __cplusplus
}
#endif

#endif /* SPLATTER_AUDIO_H */

#ifndef POPEYE_AUDIO_H
#define POPEYE_AUDIO_H

#include <stdint.h>
#include "ay8910.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define POPEYE_AUDIO_RATE       48000
#define POPEYE_AUDIO_MAX_BUF    4096
#define POPEYE_WAVEOUT_BUFS     8
#define POPEYE_WAVEOUT_SAMPLES  1024

typedef struct {
    AY8910   ay;
    uint64_t last_main_cycles;
    double   next_sample_cyc;
    float    cha_lpf;
    float    sum_lpf;
    float    hp_prev_x;
    float    hp_prev_y;
} PopeyeAudioSave;

typedef struct {
    AY8910   ay;

    uint64_t last_main_cycles;
    double   next_sample_cyc;
    double   speed_ratio;
    double   drc_ratio;

    /* Analog RC filter state matching nl_popeye.cpp */
    float    cha_lpf;
    float    sum_lpf;
    float    hp_prev_x;
    float    hp_prev_y;

    int16_t  pcm_buf[POPEYE_AUDIO_MAX_BUF * 2];
    int      pcm_count;

    int      muted;

    /* Diagnostics */
    uint64_t ay_addr_wr;
    uint64_t ay_data_wr;
    uint64_t ay_data_rd;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    HWAVEOUT hwo;
    WAVEHDR  whdr[POPEYE_WAVEOUT_BUFS];
    int16_t  wbuf[POPEYE_WAVEOUT_BUFS][POPEYE_WAVEOUT_SAMPLES * 2];
    int      wpos;
    int      waveout_open;
#endif
} PopeyeAudio;

void    popeye_audio_bind(PopeyeAudio *a);
void    popeye_audio_init(PopeyeAudio *a);
void    popeye_audio_reset(PopeyeAudio *a);
void    popeye_audio_attach_ports(PopeyeAudio *a,
                                  AyPortReadCb port_a_r,
                                  AyPortWriteCb port_b_w,
                                  void *user);
void    popeye_audio_write_addr(PopeyeAudio *a, uint64_t main_cycles, uint8_t addr);
void    popeye_audio_write_data(PopeyeAudio *a, uint64_t main_cycles, uint8_t data);
uint8_t popeye_audio_read_ay(PopeyeAudio *a, uint64_t main_cycles);
void    popeye_audio_catchup_ctx(PopeyeAudio *a, uint64_t main_cycles);
void    popeye_audio_save(const PopeyeAudio *a, PopeyeAudioSave *out);
void    popeye_audio_restore(PopeyeAudio *a, const PopeyeAudioSave *in,
                             AyPortReadCb port_a_r, AyPortWriteCb port_b_w, void *user);

/* GameDriver callbacks */
int  popeye_audio_open(void);
void popeye_audio_close(void);
void popeye_audio_set_muted(int muted);
int  popeye_audio_is_muted(void);
void popeye_audio_clear_buffers(void);
void popeye_audio_catchup(uint64_t main_cycles);
void popeye_audio_submit(void);
void popeye_audio_set_speed(double speed_ratio);

#ifdef __cplusplus
}
#endif

#endif /* POPEYE_AUDIO_H */

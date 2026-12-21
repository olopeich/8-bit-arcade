#ifndef GBERET_AUDIO_H
#define GBERET_AUDIO_H

#include <stdint.h>
#include "sn76489.h"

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

#define GBERET_AUDIO_RATE      44100
#define GBERET_AUDIO_MAX_BUF   2048
#define GBERET_WAVEOUT_BUFS    6
#define GBERET_WAVEOUT_SAMPLES 1024

typedef struct {
    Sn76489State sn_state;
    uint64_t     last_z80_cycles;
    double       sn_cyc_accum;
    double       out_accum;
    double       mix_sum;
    int          mix_count;
    double       hpf_prev_in;
    double       hpf_prev_out;
} GberetAudioSave;

typedef struct GberetAudio {
    Sn76489  sn;

    uint64_t last_z80_cycles;
    double   sn_cyc_accum;
    double   out_accum;
    double   mix_sum;
    int      mix_count;
    double   hpf_prev_in;
    double   hpf_prev_out;

    int16_t  pcm_buf[GBERET_AUDIO_MAX_BUF * 2];
    int      pcm_count;

    int      enabled;
    int      muted;
    double   speed_ratio;

    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    HWAVEOUT hwo;
    int      waveout_open;
    WAVEHDR  whdr[GBERET_WAVEOUT_BUFS];
    int16_t  wbuf[GBERET_WAVEOUT_BUFS][GBERET_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} GberetAudio;

void gberet_audio_init(GberetAudio *a);
void gberet_audio_reset(GberetAudio *a, uint64_t z80_cycles);
void gberet_audio_catchup(GberetAudio *a, uint64_t z80_cycles);
void gberet_audio_write(GberetAudio *a, uint64_t z80_cycles, uint8_t data);

void gberet_audio_save(const GberetAudio *a, GberetAudioSave *out);
void gberet_audio_restore(GberetAudio *a, const GberetAudioSave *in);

int  gberet_audio_open_waveout(GberetAudio *a);
void gberet_audio_close_waveout(GberetAudio *a);
void gberet_audio_submit(GberetAudio *a);
void gberet_audio_clear_buffers(GberetAudio *a);

#ifdef __cplusplus
}
#endif

#endif /* GBERET_AUDIO_H */

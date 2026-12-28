#ifndef ATETRIS_AUDIO_H
#define ATETRIS_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "pokey.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ATETRIS_AUDIO_RATE      44100
#define ATETRIS_AUDIO_MAX_BUF   4096
#define ATETRIS_WAVEOUT_BUFS    16
#define ATETRIS_WAVEOUT_SAMPLES 1024

typedef struct {
    Pokey    pokey[2];
    uint64_t last_cpu_cycles;
    double   sample_phase;
    int64_t  acc0;
    int64_t  acc1;
    uint32_t acc_count;
    float    hpf_x;
    float    hpf_y;
} AtetrisAudioSave;

typedef struct AtetrisAudio {
    Pokey    pokey[2];
    uint64_t last_cpu_cycles;
    double   sample_phase;
    int64_t  acc0;
    int64_t  acc1;
    uint32_t acc_count;
    float    hpf_x;
    float    hpf_y;

    int      enabled;
    int      muted;
    double   speed_ratio;
    double   drc_ratio;
    int      pcm_count;
    int16_t  pcm_buf[ATETRIS_AUDIO_MAX_BUF * 2];

    /* Diagnostics */
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[ATETRIS_WAVEOUT_BUFS];
    int16_t  wbuf[ATETRIS_WAVEOUT_BUFS][ATETRIS_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} AtetrisAudio;

void    atetris_audio_bind(AtetrisAudio *a);
void    atetris_audio_reset(AtetrisAudio *a);
uint8_t atetris_audio_read(AtetrisAudio *a, uint64_t cpu_cycles, int chip, uint8_t reg);
void    atetris_audio_write(AtetrisAudio *a, uint64_t cpu_cycles, int chip, uint8_t reg, uint8_t val);

void atetris_audio_save(const AtetrisAudio *a, AtetrisAudioSave *out);
void atetris_audio_restore(AtetrisAudio *a, const AtetrisAudioSave *in);

/* GameDriver callbacks */
int  atetris_audio_open(void);
void atetris_audio_close(void);
void atetris_audio_set_muted(int muted);
int  atetris_audio_is_muted(void);
void atetris_audio_clear_buffers(void);
void atetris_audio_catchup(uint64_t cpu_cycles);
void atetris_audio_submit(void);
void atetris_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* ATETRIS_AUDIO_H */

#ifndef DKJR_AUDIO_H
#define DKJR_AUDIO_H

#include <stdint.h>
#include "i8035.h"
#include "discrete.h"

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

#define DKJR_AUDIO_RATE      44100
#define DKJR_AUDIO_MAX_BUF   2048
#define DKJR_WAVEOUT_BUFS    6
#define DKJR_WAVEOUT_SAMPLES 1024

typedef struct {
    I8035State   mcu_state;
    DkjrDiscrete disc;
    uint64_t     last_z80_cycles;
    double       mcu_cyc_accum;
    double       sample_cyc_accum;
    double       env;
    double       lpf_z1;
    double       lpf_z2;
    double       dc_prev_in;
    double       dc_prev_out;
} DkjrAudioSave;

typedef struct DkjrAudio {
    I8035        mcu;
    DkjrDiscrete disc;

    uint64_t last_z80_cycles;
    double   mcu_cyc_accum;
    double   sample_cyc_accum;

    double   env;
    double   env_decay;
    double   b0, b1, b2, a1, a2;
    double   lpf_z1, lpf_z2;
    double   dc_r;
    double   dc_prev_in, dc_prev_out;

    int16_t  pcm_buf[DKJR_AUDIO_MAX_BUF * 2];
    int      pcm_count;

    int      enabled;
    int      muted;
    double   speed_ratio;

    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    HWAVEOUT hwo;
    int      waveout_open;
    WAVEHDR  whdr[DKJR_WAVEOUT_BUFS];
    int16_t  wbuf[DKJR_WAVEOUT_BUFS][DKJR_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} DkjrAudio;

int  dkjr_audio_load_roms(DkjrAudio *a, const char *rom_dir);
void dkjr_audio_reset(DkjrAudio *a, uint64_t z80_cycles);
void dkjr_audio_catchup(DkjrAudio *a, uint64_t z80_cycles);
void dkjr_audio_set_discrete(DkjrAudio *a, uint8_t bit_idx, uint8_t val);

void dkjr_audio_save(const DkjrAudio *a, DkjrAudioSave *out);
void dkjr_audio_restore(DkjrAudio *a, const DkjrAudioSave *in);

int  dkjr_audio_open_waveout(DkjrAudio *a);
void dkjr_audio_close_waveout(DkjrAudio *a);
void dkjr_audio_submit(DkjrAudio *a);
void dkjr_audio_clear_buffers(DkjrAudio *a);

#ifdef __cplusplus
}
#endif

#endif /* DKJR_AUDIO_H */

#ifndef DKONG_AUDIO_H
#define DKONG_AUDIO_H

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

#define DKONG_AUDIO_RATE       44100
#define DKONG_AUDIO_MAX_BUF    2048
#define DKONG_WAVEOUT_BUFS     6
#define DKONG_WAVEOUT_SAMPLES  1024

/* POD serializable filter + sync state (for save-state v3) */
typedef struct {
    I8035State    mcu_state;
    DkongDiscrete disc;
    uint64_t      last_z80_cycles;
    double        mcu_cyc_accum;
    double        sample_cyc_accum;
    double        env;
    double        lpf_z1;
    double        lpf_z2;
    double        dc_prev_in;
    double        dc_prev_out;
} DkongAudioSave;

typedef struct DkongAudio {
    I8035         mcu;
    DkongDiscrete disc;

    /* Cycle synchronization */
    uint64_t last_z80_cycles;
    double   mcu_cyc_accum;
    double   sample_cyc_accum;

    /* Analog DAC output stage (P2.7 decay + Sallen-Key 1916 Hz Q=0.74 + DC blocker) */
    double   env;
    double   env_decay;
    double   b0, b1, b2, a1, a2;
    double   lpf_z1, lpf_z2;
    double   dc_r;
    double   dc_prev_in, dc_prev_out;

    /* Per-frame PCM accumulation buffer (stereo interleaved 16-bit) */
    int16_t  pcm_buf[DKONG_AUDIO_MAX_BUF * 2];
    int      pcm_count;

    int      enabled;
    int      muted;
    double   speed_ratio;

    /* Diagnostics */
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    HWAVEOUT hwo;
    int      waveout_open;
    WAVEHDR  whdr[DKONG_WAVEOUT_BUFS];
    int16_t  wbuf[DKONG_WAVEOUT_BUFS][DKONG_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} DkongAudio;

int  dkong_audio_load_roms(DkongAudio *a, const char *rom_dir);
void dkong_audio_reset(DkongAudio *a, uint64_t z80_cycles);
void dkong_audio_catchup(DkongAudio *a, uint64_t z80_cycles);
void dkong_audio_set_discrete(DkongAudio *a, uint8_t bit_idx, uint8_t val);

void dkong_audio_save(const DkongAudio *a, DkongAudioSave *out);
void dkong_audio_restore(DkongAudio *a, const DkongAudioSave *in);

int  dkong_audio_open_waveout(DkongAudio *a);
void dkong_audio_close_waveout(DkongAudio *a);
void dkong_audio_submit(DkongAudio *a);
void dkong_audio_clear_buffers(DkongAudio *a);

#ifdef __cplusplus
}
#endif

#endif /* DKONG_AUDIO_H */

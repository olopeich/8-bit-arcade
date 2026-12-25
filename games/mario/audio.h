#ifndef MARIO_AUDIO_H
#define MARIO_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "i8039.h"
#include "discrete.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MARIO_AUDIO_RATE      44100
#define MARIO_AUDIO_MAX_BUF   4096
#define MARIO_WAVEOUT_BUFS    6
#define MARIO_WAVEOUT_SAMPLES 735

typedef struct {
    I8039State    mcu_state;
    MarioDiscrete disc;
    uint64_t      last_z80_cycles;
    double        mcu_cyc_accum;
    double        sample_cyc_accum;
    double        dc_prev_in;
    double        dc_prev_out;
} MarioAudioSave;

typedef struct MarioAudio {
    I8039         mcu;
    MarioDiscrete disc;

    uint64_t last_z80_cycles;
    double   mcu_cyc_accum;
    double   sample_cyc_accum;
    double   dc_prev_in;
    double   dc_prev_out;
    double   dc_r;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[MARIO_AUDIO_MAX_BUF * 2];

    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[MARIO_WAVEOUT_BUFS];
    int16_t  wbuf[MARIO_WAVEOUT_BUFS][MARIO_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} MarioAudio;

int  mario_audio_load_roms(MarioAudio *a, const char *rom_dir);
void mario_audio_reset(MarioAudio *a, uint64_t z80_cycles);
void mario_audio_latch0_w(MarioAudio *a, uint64_t z80_cycles, uint8_t val);
void mario_audio_samples_w(MarioAudio *a, uint64_t z80_cycles, uint8_t off, uint8_t val);
void mario_audio_walk_w(MarioAudio *a, uint64_t z80_cycles, int player);
void mario_audio_catchup(MarioAudio *a, uint64_t z80_cycles);

void mario_audio_save(const MarioAudio *a, MarioAudioSave *out);
void mario_audio_restore(MarioAudio *a, const MarioAudioSave *in);

int  mario_audio_open_waveout(MarioAudio *a);
void mario_audio_close_waveout(MarioAudio *a);
void mario_audio_clear_buffers(MarioAudio *a);
void mario_audio_submit(MarioAudio *a);

#ifdef __cplusplus
}
#endif

#endif /* MARIO_AUDIO_H */

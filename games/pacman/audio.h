#ifndef PACMAN_AUDIO_H
#define PACMAN_AUDIO_H

#include <stdint.h>
#include "namco_wsg.h"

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

#define PACMAN_AUDIO_RATE      44100
#define PACMAN_AUDIO_MAX_BUF   2048
#define PACMAN_WAVEOUT_BUFS    6
#define PACMAN_WAVEOUT_SAMPLES 1024

typedef struct {
    NamcoWsgState wsg_state;
    uint64_t      last_z80_cycles;
    double        wsg_cyc_accum;
    double        out_accum;
    double        mix_sum;
    int           mix_count;
} PacmanAudioSave;

typedef struct PacmanAudio {
    NamcoWsg wsg;

    uint64_t last_z80_cycles;
    double   wsg_cyc_accum;
    double   out_accum;
    double   mix_sum;
    int      mix_count;

    int16_t  pcm_buf[PACMAN_AUDIO_MAX_BUF * 2];
    int      pcm_count;

    int      enabled;
    int      muted;
    double   speed_ratio;

    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    HWAVEOUT hwo;
    int      waveout_open;
    WAVEHDR  whdr[PACMAN_WAVEOUT_BUFS];
    int16_t  wbuf[PACMAN_WAVEOUT_BUFS][PACMAN_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} PacmanAudio;

int  pacman_audio_load_roms(PacmanAudio *a, const char *rom_dir);
void pacman_audio_reset(PacmanAudio *a, uint64_t z80_cycles);
void pacman_audio_catchup(PacmanAudio *a, uint64_t z80_cycles);

void pacman_audio_save(const PacmanAudio *a, PacmanAudioSave *out);
void pacman_audio_restore(PacmanAudio *a, const PacmanAudioSave *in);

int  pacman_audio_open_waveout(PacmanAudio *a);
void pacman_audio_close_waveout(PacmanAudio *a);
void pacman_audio_submit(PacmanAudio *a);
void pacman_audio_clear_buffers(PacmanAudio *a);

#ifdef __cplusplus
}
#endif

#endif /* PACMAN_AUDIO_H */

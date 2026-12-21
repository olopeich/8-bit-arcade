#ifndef PENGO_AUDIO_H
#define PENGO_AUDIO_H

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

#define PENGO_AUDIO_RATE      44100
#define PENGO_AUDIO_MAX_BUF   2048
#define PENGO_WAVEOUT_BUFS    6
#define PENGO_WAVEOUT_SAMPLES 1024

typedef struct {
    NamcoWsgState wsg_state;
    uint64_t      last_z80_cycles;
    double        wsg_cyc_accum;
    double        out_accum;
    double        mix_sum;
    int           mix_count;
} PengoAudioSave;

typedef struct PengoAudio {
    NamcoWsg wsg;

    uint64_t last_z80_cycles;
    double   wsg_cyc_accum;
    double   out_accum;
    double   mix_sum;
    int      mix_count;

    int16_t  pcm_buf[PENGO_AUDIO_MAX_BUF * 2];
    int      pcm_count;

    int      enabled;
    int      muted;
    double   speed_ratio;

    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    HWAVEOUT hwo;
    int      waveout_open;
    WAVEHDR  whdr[PENGO_WAVEOUT_BUFS];
    int16_t  wbuf[PENGO_WAVEOUT_BUFS][PENGO_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} PengoAudio;

int  pengo_audio_load_roms(PengoAudio *a, const char *rom_dir);
void pengo_audio_reset(PengoAudio *a, uint64_t z80_cycles);
void pengo_audio_catchup(PengoAudio *a, uint64_t z80_cycles);

void pengo_audio_save(const PengoAudio *a, PengoAudioSave *out);
void pengo_audio_restore(PengoAudio *a, const PengoAudioSave *in);

int  pengo_audio_open_waveout(PengoAudio *a);
void pengo_audio_close_waveout(PengoAudio *a);
void pengo_audio_submit(PengoAudio *a);
void pengo_audio_clear_buffers(PengoAudio *a);

#ifdef __cplusplus
}
#endif

#endif /* PENGO_AUDIO_H */

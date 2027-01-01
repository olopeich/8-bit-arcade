#ifndef PANG_AUDIO_H
#define PANG_AUDIO_H

#include "ym2413.h"
#include "okim6295.h"

#include <stdint.h>
#include <stdio.h>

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

#define PANG_AUDIO_RATE      48000
#define PANG_AUDIO_MAX_BUF   4096
#define PANG_WAVEOUT_BUFS    12
#define PANG_WAVEOUT_SAMPLES 1024

#define PANG_OKI_REGION_SIZE 0x80000u
#define PANG_OKI_BANK_SIZE   0x40000u

typedef struct {
    Ym2413   ym;
    OkiM6295 oki;
    uint8_t  oki_bank;
    uint8_t  pad0[3];
    uint64_t last_main_cycles;
    double   next_sample_cyc;
    float    hp_prev_x;
    float    hp_prev_y;
} PangAudioSave;

typedef struct PangAudio {
    uint8_t  oki_rom[PANG_OKI_REGION_SIZE]; /* pw_01.1d at 0x00000..0x1FFFF */
    Ym2413   ym;
    OkiM6295 oki;
    uint8_t  oki_bank;

    uint64_t last_main_cycles;
    double   next_sample_cyc;
    float    hp_prev_x;
    float    hp_prev_y;

    int      muted;
    double   speed_ratio;
    double   drc_ratio;
    int      pcm_count;
    int16_t  pcm_buf[PANG_AUDIO_MAX_BUF * 2];

    /* Optional WAV capture */
    FILE    *wav_fp;
    uint32_t wav_samples;

    /* Diagnostics */
    uint64_t ym_writes;
    uint64_t oki_writes;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[PANG_WAVEOUT_BUFS];
    int16_t  wbuf[PANG_WAVEOUT_BUFS][PANG_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} PangAudio;

void pang_audio_bind(PangAudio *a);
int  pang_audio_load_roms(PangAudio *a, const char *rom_dir);
void pang_audio_reset(PangAudio *a);

void pang_audio_catchup_ctx(PangAudio *a, uint64_t main_cycles);
void pang_audio_ym_addr_w(PangAudio *a, uint64_t main_cycles, uint8_t addr);
void pang_audio_ym_data_w(PangAudio *a, uint64_t main_cycles, uint8_t data);
void pang_audio_oki_w(PangAudio *a, uint64_t main_cycles, uint8_t data);
void pang_audio_set_oki_bank(PangAudio *a, uint64_t main_cycles, uint8_t bank);

void pang_audio_save(const PangAudio *a, PangAudioSave *out);
void pang_audio_restore(PangAudio *a, const PangAudioSave *in);

int  pang_audio_start_wav(PangAudio *a, const char *path);
void pang_audio_stop_wav(PangAudio *a);

int  pang_audio_open(void);
void pang_audio_close(void);
int  pang_audio_is_open(void);
void pang_audio_set_muted(int muted);
int  pang_audio_is_muted(void);
void pang_audio_clear_buffers(void);
void pang_audio_catchup(uint64_t main_cycles);
void pang_audio_submit(void);
void pang_audio_set_speed(double speed_ratio);

#ifdef __cplusplus
}
#endif

#endif /* PANG_AUDIO_H */

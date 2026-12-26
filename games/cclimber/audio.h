#ifndef CCLIMBER_AUDIO_H
#define CCLIMBER_AUDIO_H

#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif

#include <windows.h>
#include <mmsystem.h>
#include <stdint.h>

#include "ay8910.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CCLIMBER_AUDIO_RATE      44100
#define CCLIMBER_Z80_CLOCK_HZ    3072000.0
#define CCLIMBER_AY_CLOCK_HZ     1536000u
#define CCLIMBER_WAVEOUT_BUFS    6
#define CCLIMBER_WAVEOUT_SAMPLES 1024
#define CCLIMBER_RING_SAMPLES    16384

typedef struct {
    AY8910   ay;
    uint16_t sample_addr;
    uint8_t  start_addr;
    uint8_t  loop_addr;
    uint8_t  sample_rate;
    uint8_t  sample_volume;
    uint8_t  sample_trigger;
    float    dac_level;
    double   pcm_z80_accum;
    uint64_t last_z80_cyc;
    double   z80_sample_accum;
    double   dc_x1;
    double   dc_y1;
    uint64_t ay_writes;
    uint64_t pcm_triggers;
} CclimberAudioSave;

typedef struct {
    uint8_t  sample_rom[0x2000];
    AY8910   ay;

    uint16_t sample_addr;
    uint8_t  start_addr;
    uint8_t  loop_addr;
    uint8_t  sample_rate;
    uint8_t  sample_volume;
    uint8_t  sample_trigger;
    float    dac_level;
    double   pcm_z80_accum;

    uint64_t last_z80_cyc;
    double   z80_sample_accum;

    /* High-pass DC blocker */
    double   dc_x1;
    double   dc_y1;
    double   dc_r;

    /* Diagnostics */
    uint64_t ay_writes;
    uint64_t pcm_triggers;
    int16_t  peak_sample;

    /* Audio output ring buffer */
    int16_t  ring[CCLIMBER_RING_SAMPLES];
    uint32_t ring_rd;
    uint32_t ring_wr;
    int      muted;
    double   speed_ratio;

    /* WinMM waveOut handle and buffers */
    HWAVEOUT hwo;
    WAVEHDR  whdr[CCLIMBER_WAVEOUT_BUFS];
    int16_t  wbuf[CCLIMBER_WAVEOUT_BUFS][CCLIMBER_WAVEOUT_SAMPLES * 2];
    int      waveout_open;
} CclimberAudio;

int     cclimber_audio_load_roms(CclimberAudio *a, const char *rom_dir);
void    cclimber_audio_reset(CclimberAudio *a, uint64_t z80_cycles);
void    cclimber_audio_catchup(CclimberAudio *a, uint64_t z80_cycles);
void    cclimber_audio_ay_addr_w(CclimberAudio *a, uint8_t addr, uint64_t z80_cycles);
void    cclimber_audio_ay_data_w(CclimberAudio *a, uint8_t data, uint64_t z80_cycles);
uint8_t cclimber_audio_ay_data_r(CclimberAudio *a);
void    cclimber_audio_sample_rate_w(CclimberAudio *a, uint8_t data, uint64_t z80_cycles);
void    cclimber_audio_sample_volume_w(CclimberAudio *a, uint8_t data, uint64_t z80_cycles);
void    cclimber_audio_sample_trigger_w(CclimberAudio *a, int state, uint64_t z80_cycles);

int     cclimber_audio_open_waveout(CclimberAudio *a);
void    cclimber_audio_close_waveout(CclimberAudio *a);
void    cclimber_audio_clear_buffers(CclimberAudio *a);
void    cclimber_audio_submit(CclimberAudio *a);

void    cclimber_audio_save(const CclimberAudio *a, CclimberAudioSave *out);
void    cclimber_audio_restore(CclimberAudio *a, const CclimberAudioSave *in);

#ifdef __cplusplus
}
#endif

#endif /* CCLIMBER_AUDIO_H */

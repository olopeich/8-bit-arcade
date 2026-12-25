#ifndef BAGMAN_AUDIO_H
#define BAGMAN_AUDIO_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdint.h>

#include "ay8910.h"
#include "tms5110.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BAGMAN_Z80_CLOCK_HZ    3072000.0
#define BAGMAN_AY_CLOCK_HZ     1536000u
#define BAGMAN_TMS_PROM_HZ     320000.0
#define BAGMAN_TMS_RATE_HZ     8000.0
#define BAGMAN_AUDIO_RATE      44100
#define BAGMAN_RING_SAMPLES    16384
#define BAGMAN_WAVEOUT_BUFS    6
#define BAGMAN_WAVEOUT_SAMPLES 735

typedef struct {
    AY8910   ay;
    TMS5110A tms;
    uint8_t  tms_latch[8];
    int16_t  tms_prev;
    int16_t  tms_curr;
    double   tms_phase;
    double   tms_lpf;
    double   tms_prom_accum;
    double   tms_smp_accum;
    double   last_z80_cyc;
    double   z80_sample_accum;
    double   dc_x1;
    double   dc_y1;
    uint64_t ay_writes;
    uint64_t speech_triggers;
} BagmanAudioSave;

typedef struct BagmanAudio {
    AY8910   ay;
    TMS5110A tms;
    uint8_t  ctrl_prom[32];
    uint8_t  speech_rom[0x2000];
    uint8_t  tms_latch[8];

    int16_t  tms_prev;
    int16_t  tms_curr;
    double   tms_phase;
    double   tms_lpf;
    double   tms_prom_accum;
    double   tms_smp_accum;
    uint64_t last_z80_cyc;
    double   z80_sample_accum;

    double   dc_x1;
    double   dc_y1;
    double   dc_r;
    double   speed_ratio;

    int      muted;
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[BAGMAN_WAVEOUT_BUFS];
    int16_t  wbuf[BAGMAN_WAVEOUT_BUFS][BAGMAN_WAVEOUT_SAMPLES * 2];

    int16_t  ring[BAGMAN_RING_SAMPLES];
    uint32_t ring_rd;
    uint32_t ring_wr;

    uint64_t ay_writes;
    uint64_t speech_triggers;
    int16_t  peak_sample;
} BagmanAudio;

int     bagman_audio_load_roms(BagmanAudio *a, const char *rom_dir);
void    bagman_audio_reset(BagmanAudio *a, uint64_t z80_cycles);
void    bagman_audio_set_input_callbacks(BagmanAudio *a, AyPortReadCb pa, AyPortReadCb pb, void *user);
void    bagman_audio_catchup(BagmanAudio *a, uint64_t z80_cycles);
void    bagman_audio_ay_addr_w(BagmanAudio *a, uint8_t addr, uint64_t z80_cycles);
void    bagman_audio_ay_data_w(BagmanAudio *a, uint8_t data, uint64_t z80_cycles);
uint8_t bagman_audio_ay_data_r(BagmanAudio *a);
void    bagman_audio_speech_latch_w(BagmanAudio *a, uint8_t bit, uint8_t val, uint64_t z80_cycles);

int     bagman_audio_open_waveout(BagmanAudio *a);
void    bagman_audio_close_waveout(BagmanAudio *a);
void    bagman_audio_clear_buffers(BagmanAudio *a);
void    bagman_audio_submit(BagmanAudio *a);
void    bagman_audio_save(const BagmanAudio *a, BagmanAudioSave *out);
void    bagman_audio_restore(BagmanAudio *a, const BagmanAudioSave *in);

#ifdef __cplusplus
}
#endif

#endif /* BAGMAN_AUDIO_H */

#ifndef DORUNRUN_AUDIO_H
#define DORUNRUN_AUDIO_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdint.h>

#include "sn76489.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DORUNRUN_SUB_CLOCK_HZ    4000000.0
#define DORUNRUN_SN_STEP_HZ      250000.0 /* 4 MHz / 16 */
#define DORUNRUN_AUDIO_RATE      44100
#define DORUNRUN_RING_SAMPLES    16384
#define DORUNRUN_WAVEOUT_BUFS    6
#define DORUNRUN_WAVEOUT_SAMPLES 735

typedef struct {
    Sn76489State sn[4];
    uint64_t     last_sub_cyc;
    double       tick_accum;
    double       sample_accum;
    double       sample_sum;
    uint32_t     sample_cnt;
    double       dc_x1;
    double       dc_y1;
    uint64_t     sn_writes[4];
} DorunrunAudioSave;

typedef struct DorunrunAudio {
    Sn76489  sn[4];
    uint64_t last_sub_cyc;
    double   tick_accum;
    double   sample_accum;
    double   sample_sum;
    uint32_t sample_cnt;

    double   dc_x1;
    double   dc_y1;
    double   dc_r;
    double   speed_ratio;

    int      muted;
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[DORUNRUN_WAVEOUT_BUFS];
    int16_t  wbuf[DORUNRUN_WAVEOUT_BUFS][DORUNRUN_WAVEOUT_SAMPLES * 2];

    int16_t  ring[DORUNRUN_RING_SAMPLES];
    uint32_t ring_rd;
    uint32_t ring_wr;

    uint64_t sn_writes[4];
    int16_t  peak_sample;
} DorunrunAudio;

void dorunrun_audio_init(DorunrunAudio *a);
void dorunrun_audio_reset(DorunrunAudio *a, uint64_t sub_cycles);
void dorunrun_audio_catchup(DorunrunAudio *a, uint64_t sub_cycles);
void dorunrun_audio_write(DorunrunAudio *a, int chip, uint8_t data, uint64_t sub_cycles);

int  dorunrun_audio_open_waveout(DorunrunAudio *a);
void dorunrun_audio_close_waveout(DorunrunAudio *a);
void dorunrun_audio_clear_buffers(DorunrunAudio *a);
void dorunrun_audio_submit(DorunrunAudio *a);
void dorunrun_audio_save(const DorunrunAudio *a, DorunrunAudioSave *out);
void dorunrun_audio_restore(DorunrunAudio *a, const DorunrunAudioSave *in);

#ifdef __cplusplus
}
#endif

#endif /* DORUNRUN_AUDIO_H */

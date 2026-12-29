#ifndef SHAOLINS_AUDIO_H
#define SHAOLINS_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "sn76489.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Shao-lin's Road dual SN76489A audio synthesizer (BSD-3-Clause).
 * Reference specification: MAME src/mame/konami/shaolins.cpp.
 *   sn1 (0x0300): 18.432 MHz / 12 = 1.536 MHz (1 internal tick / 16 MC6809 cycles)
 *   sn2 (0x0400): 18.432 MHz / 6  = 3.072 MHz (1 internal tick / 8 MC6809 cycles)
 */

#define SHAOLINS_AUDIO_RATE      44100
#define SHAOLINS_AUDIO_MAX_BUF   4096
#define SHAOLINS_WAVEOUT_BUFS    8
#define SHAOLINS_WAVEOUT_SAMPLES 1024

typedef struct {
    Sn76489State sn1;
    Sn76489State sn2;
    uint64_t     last_main_cyc;
    uint64_t     sn1_rem;
    uint64_t     sn2_rem;
    double       sample_accum;
    float        hp_prev_x;
    float        hp_prev_y;
} ShaolinsAudioSave;

typedef struct ShaolinsAudio {
    Sn76489  sn1;
    Sn76489  sn2;
    uint64_t last_main_cyc;
    uint64_t sn1_rem;
    uint64_t sn2_rem;
    double   sample_accum;
    int32_t  sn1_last;
    int32_t  sn2_last;
    float    hp_prev_x;
    float    hp_prev_y;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[SHAOLINS_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[SHAOLINS_WAVEOUT_BUFS];
    int16_t  wbuf[SHAOLINS_WAVEOUT_BUFS][SHAOLINS_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} ShaolinsAudio;

void shaolins_audio_bind(ShaolinsAudio *a);
void shaolins_audio_reset(ShaolinsAudio *a);
void shaolins_audio_sn1_w(ShaolinsAudio *a, uint64_t main_cyc, uint8_t val);
void shaolins_audio_sn2_w(ShaolinsAudio *a, uint64_t main_cyc, uint8_t val);
void shaolins_audio_catchup_ctx(ShaolinsAudio *a, uint64_t main_cyc);
void shaolins_audio_save(const ShaolinsAudio *a, ShaolinsAudioSave *out);
void shaolins_audio_restore(ShaolinsAudio *a, const ShaolinsAudioSave *in);

int  shaolins_audio_open_waveout(ShaolinsAudio *a);
void shaolins_audio_close_waveout(ShaolinsAudio *a);
void shaolins_audio_clear_buffers_ctx(ShaolinsAudio *a);
void shaolins_audio_submit_ctx(ShaolinsAudio *a);

/* Driver-level wrappers */
int  shaolins_audio_open(void);
void shaolins_audio_close(void);
void shaolins_audio_set_muted(int muted);
int  shaolins_audio_is_muted(void);
void shaolins_audio_clear_buffers(void);
void shaolins_audio_catchup(uint64_t cpu_cycles);
void shaolins_audio_submit(void);
void shaolins_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* SHAOLINS_AUDIO_H */

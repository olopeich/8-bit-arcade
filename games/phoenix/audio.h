#ifndef PHOENIX_AUDIO_H
#define PHOENIX_AUDIO_H

#include <stdint.h>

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

#define PHOENIX_AUDIO_RATE      44100
#define PHOENIX_AUDIO_MAX_BUF   4096
#define PHOENIX_WAVEOUT_BUFS    8
#define PHOENIX_WAVEOUT_SAMPLES 1024

typedef struct {
    /* MM6221AA (TMS36XX) melody synth */
    int      tms_tune_num;
    int      tms_tune_ofs;
    int      tms_tune_max;
    int      tms_tune_counter;
    int      tms_note_counter;
    int      tms_shift;
    int      tms_vol[12];
    int      tms_vol_counter[12];
    int      tms_counter[12];
    int      tms_freq[12];
    uint32_t tms_output;

    /* Custom CD4006 noise + C24/C25 envelopes */
    uint8_t  latch_a;
    uint8_t  latch_b;
    int      c24_counter;
    int      c24_level;
    int      c25_counter;
    int      c25_level;
    int      noise_counter;
    int      noise_polybit;
    uint32_t noise_polyoffs;
    int      noise_lp_counter;
    int      noise_lp_polybit;

    /* Discrete Effect 1 & Effect 2 oscillators */
    float    eff1_cv;
    double   eff1_phase;
    float    eff1_lp;

    double   lfo1_phase;
    double   lfo2_phase;
    float    c22_v;
    double   eff2_phase;

    /* Master DC blocker & resampling */
    uint64_t last_cpu_cycles;
    double   cyc_accum;
    float    hp_prev_x;
    float    hp_prev_y;
} PhoenixAudioSave;

typedef struct PhoenixAudio {
    uint32_t         poly18[1u << 13];
    int              tms_decay[12];
    PhoenixAudioSave st;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[PHOENIX_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    uint64_t ctrl_a_writes;
    uint64_t ctrl_b_writes;
    uint64_t melody_changes;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[PHOENIX_WAVEOUT_BUFS];
    int16_t  wbuf[PHOENIX_WAVEOUT_BUFS][PHOENIX_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} PhoenixAudio;

void phoenix_audio_init(PhoenixAudio *a);
void phoenix_audio_reset(PhoenixAudio *a, uint64_t cpu_cycles);
void phoenix_audio_catchup_ctx(PhoenixAudio *a, uint64_t cpu_cycles);
void phoenix_audio_control_a_w(PhoenixAudio *a, uint64_t cpu_cycles, uint8_t val);
void phoenix_audio_control_b_w(PhoenixAudio *a, uint64_t cpu_cycles, uint8_t val);
void phoenix_audio_save(const PhoenixAudio *a, PhoenixAudioSave *out);
void phoenix_audio_restore(PhoenixAudio *a, const PhoenixAudioSave *in);

int  phoenix_audio_open_waveout(PhoenixAudio *a);
void phoenix_audio_close_waveout(PhoenixAudio *a);
void phoenix_audio_clear_buffers_ctx(PhoenixAudio *a);
void phoenix_audio_submit_ctx(PhoenixAudio *a);

/* Driver-level wrappers bound to the global PhoenixAudio instance */
void phoenix_audio_bind(PhoenixAudio *a);
int  phoenix_audio_open(void);
void phoenix_audio_close(void);
void phoenix_audio_set_muted(int muted);
int  phoenix_audio_is_muted(void);
void phoenix_audio_clear_buffers(void);
void phoenix_audio_catchup(uint64_t cpu_cycles);
void phoenix_audio_submit(void);
void phoenix_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* PHOENIX_AUDIO_H */

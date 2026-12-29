#ifndef GALAXIAN_AUDIO_H
#define GALAXIAN_AUDIO_H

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

/* Clean-room Galaxian discrete custom audio simulator (BSD-3-Clause).
 * Exact physical circuit model of MAME src/mame/galaxian/galaxian_a.cpp.
 */

#define GALAXIAN_AUDIO_RATE      44100
#define GALAXIAN_AUDIO_MAX_BUF   4096
#define GALAXIAN_WAVEOUT_BUFS    8
#define GALAXIAN_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Hardware latch registers */
    uint8_t  lfo_val;
    uint8_t  fs_en[3];
    uint8_t  hit_en;
    uint8_t  fire_en;
    uint8_t  vol_en[2];
    uint8_t  pitch_reg;

    /* 17-bit LFSR noise (RNG_RATE/100) latched at 2V (7.92 kHz) */
    uint32_t lfsr;
    double   lfsr_phase;
    uint8_t  lfsr_out;
    double   noise_phase;
    uint8_t  noise_latched;

    /* Background 555_CC sawtooth LFO + 3 x 555 astable CV VCOs + C20 LPF */
    double   lfo_vcap;
    double   bg_vcap[3];
    uint8_t  bg_ff[3];
    double   bg_vc20;

    /* Pitch generator (1.536 MHz / (256 - pitch) -> 74LS393) */
    double   pitch_accum;
    uint8_t  pitch_cnt;

    /* HIT / explosion RCDISC5 + op-amp bandpass filter (NODE_155 -> NODE_157) */
    double   hit_vcap;
    double   hit_x1, hit_x2, hit_y1, hit_y2;

    /* FIRE / laser RC filter (C28) + 555 CV VCO + RCDISC5 (C25) + C26 HPF */
    double   fire_vc28;
    double   fire_555_vcap;
    uint8_t  fire_555_ff;
    double   fire_vc25;
    double   fire_vc26;

    /* Output coupling capacitor C46 DC blocker & timing */
    double   out_vc46;
    uint64_t last_main_cyc;
    double   sample_accum;
} GalaxianAudioSave;

typedef struct GalaxianAudio {
    GalaxianAudioSave st;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[GALAXIAN_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t reg_writes;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[GALAXIAN_WAVEOUT_BUFS];
    int16_t  wbuf[GALAXIAN_WAVEOUT_BUFS][GALAXIAN_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} GalaxianAudio;

void galaxian_audio_bind(GalaxianAudio *a);
void galaxian_audio_reset(GalaxianAudio *a);
void galaxian_audio_lfo_freq_w(GalaxianAudio *a, uint64_t main_cyc, uint8_t bit_idx, uint8_t val);
void galaxian_audio_sound_w(GalaxianAudio *a, uint64_t main_cyc, uint8_t offset, uint8_t val);
void galaxian_audio_pitch_w(GalaxianAudio *a, uint64_t main_cyc, uint8_t val);
void galaxian_audio_catchup_ctx(GalaxianAudio *a, uint64_t main_cyc);
void galaxian_audio_save(const GalaxianAudio *a, GalaxianAudioSave *out);
void galaxian_audio_restore(GalaxianAudio *a, const GalaxianAudioSave *in);

int  galaxian_audio_open_waveout(GalaxianAudio *a);
void galaxian_audio_close_waveout(GalaxianAudio *a);
void galaxian_audio_clear_buffers_ctx(GalaxianAudio *a);
void galaxian_audio_submit_ctx(GalaxianAudio *a);

/* Driver-level wrappers */
int  galaxian_audio_open(void);
void galaxian_audio_close(void);
void galaxian_audio_set_muted(int muted);
int  galaxian_audio_is_muted(void);
void galaxian_audio_clear_buffers(void);
void galaxian_audio_catchup(uint64_t cpu_cycles);
void galaxian_audio_submit(void);
void galaxian_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* GALAXIAN_AUDIO_H */

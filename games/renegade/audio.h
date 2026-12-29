#ifndef RENEGADE_AUDIO_H
#define RENEGADE_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "m6809rt.h"
#include "ym3526.h"
#include "msm5205.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RENEGADE_AUDIO_RATE      44100
#define RENEGADE_AUDIO_MAX_BUF   4096
#define RENEGADE_WAVEOUT_BUFS    8
#define RENEGADE_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Sound MC6809 architectural state */
    M6809Pair d;
    uint16_t  x, y, u, s, pc;
    uint8_t   dp, cc;
    uint8_t   irq_line, irq_hold, firq_line, nmi_line, nmi_asserted;
    uint8_t   lds_encountered, sync_wait, cwai_wait;
    uint64_t  snd_cycles;

    /* 4 KB sound RAM (0x0000..0x0FFF) */
    uint8_t   ram[0x1000];

    /* YM3526 OPL + OKI MSM5205 ADPCM */
    Ym3526    ym;
    MSM5205   msm;
    uint32_t  adpcm_pos;
    uint32_t  adpcm_end;
    uint8_t   adpcm_playing;
    uint8_t   sound_latch;
    uint8_t   prev_firq;
    uint8_t   pad0;
    uint64_t  last_main_cycles;
    double    next_ym_cyc;
    double    next_sample_cyc;
    double    next_vck_cyc;
    float     hp_prev_x;
    float     hp_prev_y;
} RenegadeAudioSave;

typedef struct RenegadeAudio {
    uint8_t  rom[0x8000];        /* n0-5.ic13 (32 KB @ 0x8000..0xFFFF) */
    uint8_t  adpcm_rom[0x18000]; /* n3-5.ic33, n4-5.ic32, n5-5.ic31 (96 KB) */
    M6809CPU snd_cpu;
    Ym3526   ym;
    MSM5205  msm;

    uint32_t adpcm_pos;
    uint32_t adpcm_end;
    uint8_t  adpcm_playing;
    uint8_t  sound_latch;
    uint8_t  prev_firq;
    uint64_t last_main_cycles;
    double   next_ym_cyc;
    double   next_sample_cyc;
    double   next_vck_cyc;
    float    hp_prev_x;
    float    hp_prev_y;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[RENEGADE_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t snd_firqs;
    uint64_t snd_missing;
    uint64_t adpcm_starts;
    uint64_t adpcm_steps;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[RENEGADE_WAVEOUT_BUFS];
    int16_t  wbuf[RENEGADE_WAVEOUT_BUFS][RENEGADE_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} RenegadeAudio;

int  renegade_audio_load_roms(RenegadeAudio *a, const char *rom_dir);
void renegade_audio_bind(RenegadeAudio *a);
void renegade_audio_reset(RenegadeAudio *a);
void renegade_audio_latch_w(RenegadeAudio *a, uint64_t main_cycles, uint8_t val);
void renegade_audio_catchup_ctx(RenegadeAudio *a, uint64_t main_cycles);
void renegade_audio_save(const RenegadeAudio *a, RenegadeAudioSave *out);
void renegade_audio_restore(RenegadeAudio *a, const RenegadeAudioSave *in);

int  renegade_audio_open_waveout(RenegadeAudio *a);
void renegade_audio_close_waveout(RenegadeAudio *a);
void renegade_audio_clear_buffers_ctx(RenegadeAudio *a);
void renegade_audio_submit_ctx(RenegadeAudio *a);

/* Driver-level wrappers bound to the global RenegadeAudio instance */
int  renegade_audio_open(void);
void renegade_audio_close(void);
void renegade_audio_set_muted(int muted);
int  renegade_audio_is_muted(void);
void renegade_audio_clear_buffers(void);
void renegade_audio_catchup(uint64_t cpu_cycles);
void renegade_audio_submit(void);
void renegade_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* RENEGADE_AUDIO_H */

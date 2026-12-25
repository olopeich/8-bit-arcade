#ifndef CONTRA_AUDIO_H
#define CONTRA_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "m6809rt.h"
#include "ym2151.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CONTRA_AUDIO_RATE      44100
#define CONTRA_AUDIO_MAX_BUF   4096
#define CONTRA_WAVEOUT_BUFS    8
#define CONTRA_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Sound MC6809E architectural state */
    M6809Pair d;
    uint16_t  x, y, u, s, pc;
    uint8_t   dp, cc;
    uint8_t   irq_line, irq_hold;
    uint8_t   firq_line, firq_hold;
    uint8_t   nmi_line, nmi_asserted;
    uint8_t   lds_encountered, sync_wait, cwai_wait;
    uint64_t  snd_cycles;

    /* 2 KB Sound RAM (0x6000..0x67FF) */
    uint8_t   ram[0x0800];

    /* Single YM2151 OPM chip */
    Ym2151    ym;

    /* Latch, resampling & DC-blocker HPF state */
    uint8_t   sound_latch;
    uint64_t  last_main_cycles;
    uint64_t  last_ym_snd_cyc;
    double    sample_accum;
    float     hp_prev_x_l, hp_prev_y_l;
    float     hp_prev_x_r, hp_prev_y_r;
} ContraAudioSave;

typedef struct ContraAudio {
    uint8_t  rom[0x8000]; /* 633e01.12a (32 KB @ 0x8000..0xFFFF) */
    M6809CPU snd_cpu;
    Ym2151   ym;

    uint8_t  sound_latch;
    uint64_t last_main_cycles;
    uint64_t last_ym_snd_cyc;
    double   sample_accum;
    float    hp_prev_x_l, hp_prev_y_l;
    float    hp_prev_x_r, hp_prev_y_r;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[CONTRA_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[CONTRA_WAVEOUT_BUFS];
    int16_t  wbuf[CONTRA_WAVEOUT_BUFS][CONTRA_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} ContraAudio;

int  contra_audio_load_roms(ContraAudio *a, const char *rom_dir);
void contra_audio_reset(ContraAudio *a);
void contra_audio_latch_w(ContraAudio *a, uint64_t main_cycles, uint8_t val);
void contra_audio_irq_trigger(ContraAudio *a, uint64_t main_cycles);
void contra_audio_catchup_ctx(ContraAudio *a, uint64_t main_cycles);
void contra_audio_save(const ContraAudio *a, ContraAudioSave *out);
void contra_audio_restore(ContraAudio *a, const ContraAudioSave *in);

int  contra_audio_open_waveout(ContraAudio *a);
void contra_audio_close_waveout(ContraAudio *a);
void contra_audio_clear_buffers_ctx(ContraAudio *a);
void contra_audio_submit_ctx(ContraAudio *a);

/* Driver-level global wrappers */
void contra_audio_bind(ContraAudio *a);
int  contra_audio_open(void);
void contra_audio_close(void);
void contra_audio_set_muted(int muted);
int  contra_audio_is_muted(void);
void contra_audio_clear_buffers(void);
void contra_audio_catchup(uint64_t cpu_cycles);
void contra_audio_submit(void);
void contra_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* CONTRA_AUDIO_H */

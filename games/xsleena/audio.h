#ifndef XSLEENA_AUDIO_H
#define XSLEENA_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "m6809rt.h"
#include "ym2203.h"

#ifdef __cplusplus
extern "C" {
#endif

#define XSLEENA_AUDIO_RATE      44100
#define XSLEENA_AUDIO_MAX_BUF   4096
#define XSLEENA_WAVEOUT_BUFS    8
#define XSLEENA_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Sound MC6809 architectural state */
    M6809Pair d;
    uint16_t  x, y, u, s, pc;
    uint8_t   dp, cc;
    uint8_t   irq_line, irq_hold, firq_line, nmi_line, nmi_asserted;
    uint8_t   lds_encountered, sync_wait, cwai_wait;
    uint64_t  snd_cycles;

    /* 2 KB sound RAM (0x0000..0x07FF) */
    uint8_t   ram[0x0800];

    /* Dual YM2203 OPN chips */
    Ym2203    ym[2];

    /* Latch, resampling & DC-blocker state */
    uint8_t   sound_latch;
    uint64_t  last_main_cycles;
    double    next_sample_cyc;
    float     hp_prev_x;
    float     hp_prev_y;
} XsleenaAudioSave;

typedef struct XsleenaAudio {
    uint8_t  rom[0x8000]; /* p2-0.ic49 (32 KB @ 0x8000..0xFFFF) */
    M6809CPU snd_cpu;
    Ym2203   ym[2];

    uint8_t  sound_latch;
    uint8_t  prev_firq;
    uint64_t last_main_cycles;
    double   next_sample_cyc;
    float    hp_prev_x;
    float    hp_prev_y;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[XSLEENA_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t snd_firqs;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[XSLEENA_WAVEOUT_BUFS];
    int16_t  wbuf[XSLEENA_WAVEOUT_BUFS][XSLEENA_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} XsleenaAudio;

int  xsleena_audio_load_roms(XsleenaAudio *a, const char *rom_dir);
void xsleena_audio_bind(XsleenaAudio *a);
void xsleena_audio_reset(XsleenaAudio *a);
int  xsleena_audio_open(void);
void xsleena_audio_close(void);
void xsleena_audio_set_muted(int muted);
int  xsleena_audio_is_muted(void);
void xsleena_audio_clear_buffers(void);
void xsleena_audio_catchup(uint64_t main_cycles);
void xsleena_audio_catchup_ctx(XsleenaAudio *a, uint64_t main_cycles);
void xsleena_audio_submit(void);
void xsleena_audio_set_speed(double ratio);
void xsleena_audio_write_latch(XsleenaAudio *a, uint8_t val, uint64_t main_cycles);
void xsleena_audio_save(const XsleenaAudio *a, XsleenaAudioSave *out);
void xsleena_audio_load(XsleenaAudio *a, const XsleenaAudioSave *in);

#ifdef __cplusplus
}
#endif

#endif /* XSLEENA_AUDIO_H */

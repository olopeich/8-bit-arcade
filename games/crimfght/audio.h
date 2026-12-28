#ifndef CRIMFGHT_AUDIO_H
#define CRIMFGHT_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "cpurt.h"
#include "ym2151.h"
#include "k007232.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CRIMFGHT_AUDIO_RATE      44100
#define CRIMFGHT_AUDIO_MAX_BUF   4096
#define CRIMFGHT_WAVEOUT_BUFS    12
#define CRIMFGHT_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Z80 Sound CPU state */
    Z80Pair  af, bc, de, hl, af2, bc2, de2, hl2, ix, iy;
    uint16_t sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted, nmi_pending, irq_pending, ei_delay, pad0;
    uint16_t irq_vec;
    uint64_t snd_cycles;

    /* 2 KB Sound RAM (0x8000..0x87FF) */
    uint8_t  ram[0x0800];

    Ym2151   ym;
    K007232  pcm;

    uint8_t  sound_latch;
    uint8_t  pad1[7];
    uint64_t last_main_cycles;
    uint64_t last_audio_snd_cyc;
    double   sample_accum;
    float    hp_prev_x_l, hp_prev_y_l;
    float    hp_prev_x_r, hp_prev_y_r;
} CrimfghtAudioSave;

typedef struct CrimfghtAudio {
    uint8_t  rom[0x8000];     /* 821l01.h4 (32 KB Z80 sound ROM) */
    uint8_t  pcm_rom[0x40000];/* 821k03.e5 (256 KB K007232 PCM ROM) */
    Z80CPU   snd_cpu;
    Ym2151   ym;
    K007232  pcm;

    uint8_t  sound_latch;
    uint64_t last_main_cycles;
    uint64_t last_audio_snd_cyc;
    double   sample_accum;
    float    hp_prev_x_l, hp_prev_y_l;
    float    hp_prev_x_r, hp_prev_y_r;

    int      enabled;
    int      muted;
    double   speed_ratio;
    double   drc_ratio;
    int      pcm_count;
    int16_t  pcm_buf[CRIMFGHT_AUDIO_MAX_BUF * 2];

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t latch_reads;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[CRIMFGHT_WAVEOUT_BUFS];
    int16_t  wbuf[CRIMFGHT_WAVEOUT_BUFS][CRIMFGHT_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} CrimfghtAudio;

void crimfght_audio_bind(CrimfghtAudio *a);
int  crimfght_audio_load_roms(CrimfghtAudio *a, const char *rom_dir);
void crimfght_audio_reset(CrimfghtAudio *a);
void crimfght_audio_catchup_ctx(CrimfghtAudio *a, uint64_t main_cycles);
void crimfght_audio_command_w(CrimfghtAudio *a, uint64_t main_cycles, uint8_t val);

void crimfght_audio_save(const CrimfghtAudio *a, CrimfghtAudioSave *out);
void crimfght_audio_restore(CrimfghtAudio *a, const CrimfghtAudioSave *in);

/* GameDriver callbacks */
int  crimfght_audio_open(void);
void crimfght_audio_close(void);
void crimfght_audio_set_muted(int muted);
int  crimfght_audio_is_muted(void);
void crimfght_audio_clear_buffers(void);
void crimfght_audio_catchup(uint64_t main_cycles);
void crimfght_audio_submit(void);
void crimfght_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* CRIMFGHT_AUDIO_H */

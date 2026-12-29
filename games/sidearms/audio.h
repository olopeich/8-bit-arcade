#ifndef SIDEARMS_AUDIO_H
#define SIDEARMS_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "cpurt.h"
#include "ym2203.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SIDEARMS_AUDIO_RATE      44100
#define SIDEARMS_AUDIO_MAX_BUF   4096
#define SIDEARMS_WAVEOUT_BUFS    8
#define SIDEARMS_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Sound Z80 CPU architectural state */
    Z80Pair  af, bc, de, hl;
    Z80Pair  af2, bc2, de2, hl2;
    Z80Pair  ix, iy;
    uint16_t sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted;
    uint8_t  irq_pending, ei_delay;
    uint64_t snd_cycles;

    /* 2 KB Sound RAM (0xC000..0xC7FF) */
    uint8_t  ram[0x0800];

    /* Dual YM2203 OPN chips */
    Ym2203   ym[2];

    /* Latch, IRQ & resampling state */
    uint8_t  sound_latch;
    uint8_t  prev_irq;
    uint64_t last_main_cycles;
    double   next_sample_cyc;
    float    hp_prev_x;
    float    hp_prev_y;
} SidearmsAudioSave;

typedef struct {
    uint8_t  rom[0x8000]; /* a_04k.rom (32 KB) */
    Z80CPU   snd_cpu;
    Ym2203   ym[2];

    uint8_t  sound_latch;
    uint8_t  prev_irq;
    uint64_t last_main_cycles;
    double   next_sample_cyc;
    float    hp_prev_x;
    float    hp_prev_y;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[SIDEARMS_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[SIDEARMS_WAVEOUT_BUFS];
    int16_t  wbuf[SIDEARMS_WAVEOUT_BUFS][SIDEARMS_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} SidearmsAudio;

int  sidearms_audio_load_roms(SidearmsAudio *a, const char *rom_dir);
void sidearms_audio_reset(SidearmsAudio *a);
void sidearms_audio_latch_w(SidearmsAudio *a, uint64_t main_cycles, uint8_t val);
void sidearms_audio_pulse_reset(SidearmsAudio *a, uint64_t main_cycles);
void sidearms_audio_catchup_ctx(SidearmsAudio *a, uint64_t main_cycles);
void sidearms_audio_save(const SidearmsAudio *a, SidearmsAudioSave *out);
void sidearms_audio_restore(SidearmsAudio *a, const SidearmsAudioSave *in);

int  sidearms_audio_open_waveout(SidearmsAudio *a);
void sidearms_audio_close_waveout(SidearmsAudio *a);
void sidearms_audio_clear_buffers_ctx(SidearmsAudio *a);
void sidearms_audio_submit_ctx(SidearmsAudio *a);

/* Driver-level wrappers bound to the global SidearmsAudio instance */
void sidearms_audio_bind(SidearmsAudio *a);
int  sidearms_audio_open(void);
void sidearms_audio_close(void);
void sidearms_audio_set_muted(int muted);
int  sidearms_audio_is_muted(void);
void sidearms_audio_clear_buffers(void);
void sidearms_audio_catchup(uint64_t cpu_cycles);
void sidearms_audio_submit(void);
void sidearms_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* SIDEARMS_AUDIO_H */

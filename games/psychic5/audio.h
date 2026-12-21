#ifndef PSYCHIC5_AUDIO_H
#define PSYCHIC5_AUDIO_H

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

#define PSYCHIC5_AUDIO_RATE      44100
#define PSYCHIC5_AUDIO_MAX_BUF   4096
#define PSYCHIC5_WAVEOUT_BUFS    8
#define PSYCHIC5_WAVEOUT_SAMPLES 1024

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
} Psychic5AudioSave;

typedef struct {
    uint8_t  rom[0x8000]; /* p5a (32 KB) */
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
    int16_t  pcm_buf[PSYCHIC5_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[PSYCHIC5_WAVEOUT_BUFS];
    int16_t  wbuf[PSYCHIC5_WAVEOUT_BUFS][PSYCHIC5_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} Psychic5Audio;

int  psychic5_audio_load_roms(Psychic5Audio *a, const char *rom_dir);
void psychic5_audio_reset(Psychic5Audio *a);
void psychic5_audio_latch_w(Psychic5Audio *a, uint64_t main_cycles, uint8_t val);
void psychic5_audio_catchup_ctx(Psychic5Audio *a, uint64_t main_cycles);
void psychic5_audio_save(const Psychic5Audio *a, Psychic5AudioSave *out);
void psychic5_audio_restore(Psychic5Audio *a, const Psychic5AudioSave *in);

int  psychic5_audio_open_waveout(Psychic5Audio *a);
void psychic5_audio_close_waveout(Psychic5Audio *a);
void psychic5_audio_clear_buffers_ctx(Psychic5Audio *a);
void psychic5_audio_submit_ctx(Psychic5Audio *a);

/* Driver-level wrappers bound to the global Psychic5Audio instance */
void psychic5_audio_bind(Psychic5Audio *a);
int  psychic5_audio_open(void);
void psychic5_audio_close(void);
void psychic5_audio_set_muted(int muted);
int  psychic5_audio_is_muted(void);
void psychic5_audio_clear_buffers(void);
void psychic5_audio_catchup(uint64_t cpu_cycles);
void psychic5_audio_submit(void);
void psychic5_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* PSYCHIC5_AUDIO_H */

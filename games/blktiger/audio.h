#ifndef BLKTIGER_AUDIO_H
#define BLKTIGER_AUDIO_H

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

#define BLKTIGER_AUDIO_RATE      44100
#define BLKTIGER_AUDIO_MAX_BUF   4096
#define BLKTIGER_WAVEOUT_BUFS    8
#define BLKTIGER_WAVEOUT_SAMPLES 1024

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

    /* Latch, reset, IRQ & resampling state */
    uint8_t  sound_latch;
    uint8_t  reset_asserted;
    uint8_t  prev_irq;
    uint64_t last_main_cycles;
    double   next_sample_cyc;
    float    hp_prev_x;
    float    hp_prev_y;
} BlktigerAudioSave;

typedef struct {
    uint8_t  rom[0x8000]; /* bd-06.1l (32 KB) */
    Z80CPU   snd_cpu;
    Ym2203   ym[2];

    uint8_t  sound_latch;
    uint8_t  reset_asserted;
    uint8_t  prev_irq;
    uint64_t last_main_cycles;
    double   next_sample_cyc;
    float    hp_prev_x;
    float    hp_prev_y;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[BLKTIGER_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[BLKTIGER_WAVEOUT_BUFS];
    int16_t  wbuf[BLKTIGER_WAVEOUT_BUFS][BLKTIGER_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} BlktigerAudio;

int  blktiger_audio_load_roms(BlktigerAudio *a, const char *rom_dir);
void blktiger_audio_reset(BlktigerAudio *a);
void blktiger_audio_latch_w(BlktigerAudio *a, uint64_t main_cycles, uint8_t val);
void blktiger_audio_reset_line(BlktigerAudio *a, uint64_t main_cycles, int asserted);
void blktiger_audio_catchup_ctx(BlktigerAudio *a, uint64_t main_cycles);
void blktiger_audio_save(const BlktigerAudio *a, BlktigerAudioSave *out);
void blktiger_audio_restore(BlktigerAudio *a, const BlktigerAudioSave *in);

int  blktiger_audio_open_waveout(BlktigerAudio *a);
void blktiger_audio_close_waveout(BlktigerAudio *a);
void blktiger_audio_clear_buffers_ctx(BlktigerAudio *a);
void blktiger_audio_submit_ctx(BlktigerAudio *a);

/* Driver-level wrappers bound to the global BlktigerAudio instance */
void blktiger_audio_bind(BlktigerAudio *a);
int  blktiger_audio_open(void);
void blktiger_audio_close(void);
void blktiger_audio_set_muted(int muted);
int  blktiger_audio_is_muted(void);
void blktiger_audio_clear_buffers(void);
void blktiger_audio_catchup(uint64_t cpu_cycles);
void blktiger_audio_submit(void);
void blktiger_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* BLKTIGER_AUDIO_H */

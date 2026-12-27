#ifndef BOMBJACK_AUDIO_H
#define BOMBJACK_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "cpurt.h"
#include "ay8910.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BOMBJACK_AUDIO_RATE      44100
#define BOMBJACK_AUDIO_MAX_BUF   4096
#define BOMBJACK_WAVEOUT_BUFS    8
#define BOMBJACK_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Sound Z80 CPU architectural state */
    Z80Pair  af, bc, de, hl;
    Z80Pair  af2, bc2, de2, hl2;
    Z80Pair  ix, iy;
    uint16_t sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted;
    uint8_t  nmi_pending, irq_pending, ei_delay;
    uint64_t snd_cycles;

    /* 2 KB Sound RAM (0x4000..0x47FF, mirrored across 0x4800..0x5FFF) */
    uint8_t  ram[0x0800];

    /* Triple AY-3-8910 PSG states */
    AY8910   ay[3];

    /* Latch, timing & resampling state */
    uint8_t  sound_latch;
    uint64_t last_main_cycles;
    uint64_t last_ay_snd_cyc;
    double   sample_accum;
    float    hp_prev_x;
    float    hp_prev_y;
} BombjackAudioSave;

typedef struct BombjackAudio {
    uint8_t  rom[0x2000]; /* 01_h03t.bin (8 KB) */
    Z80CPU   snd_cpu;
    AY8910   ay[3];       /* 3 x AY-3-8910 @ 1.500 MHz (CLOCK_X2 / 8) */

    uint8_t  sound_latch;
    uint64_t last_main_cycles;
    uint64_t last_ay_snd_cyc;
    double   sample_accum;
    float    hp_prev_x;
    float    hp_prev_y;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[BOMBJACK_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t snd_nmis;
    uint64_t latch_reads;
    uint64_t ay_writes;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[BOMBJACK_WAVEOUT_BUFS];
    int16_t  wbuf[BOMBJACK_WAVEOUT_BUFS][BOMBJACK_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} BombjackAudio;

int  bombjack_audio_load_roms(BombjackAudio *a, const char *rom_dir);
void bombjack_audio_reset(BombjackAudio *a);
void bombjack_audio_latch_w(BombjackAudio *a, uint64_t main_cycles, uint8_t val);
void bombjack_audio_vblank_nmi(BombjackAudio *a, uint64_t main_cycles);
void bombjack_audio_catchup_ctx(BombjackAudio *a, uint64_t main_cycles);
void bombjack_audio_save(const BombjackAudio *a, BombjackAudioSave *out);
void bombjack_audio_restore(BombjackAudio *a, const BombjackAudioSave *in);

int  bombjack_audio_open_waveout(BombjackAudio *a);
void bombjack_audio_close_waveout(BombjackAudio *a);
void bombjack_audio_clear_buffers_ctx(BombjackAudio *a);
void bombjack_audio_submit_ctx(BombjackAudio *a);

/* Driver-level wrappers bound to the global BombjackAudio instance */
void bombjack_audio_bind(BombjackAudio *a);
int  bombjack_audio_open(void);
void bombjack_audio_close(void);
void bombjack_audio_set_muted(int muted);
int  bombjack_audio_is_muted(void);
void bombjack_audio_clear_buffers(void);
void bombjack_audio_catchup(uint64_t cpu_cycles);
void bombjack_audio_submit(void);
void bombjack_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* BOMBJACK_AUDIO_H */

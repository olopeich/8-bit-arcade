#ifndef MIKIE_AUDIO_H
#define MIKIE_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "cpurt.h"
#include "sn76489.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MIKIE_AUDIO_RATE      44100
#define MIKIE_AUDIO_MAX_BUF   4096
#define MIKIE_WAVEOUT_BUFS    8
#define MIKIE_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Sound Z80 CPU architectural state */
    Z80Pair  af, bc, de, hl;
    Z80Pair  af2, bc2, de2, hl2;
    Z80Pair  ix, iy;
    uint16_t sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted;
    uint8_t  irq_pending, ei_delay;
    uint64_t snd_cycles;

    /* 1 KB Sound RAM (0x4000..0x43FF) */
    uint8_t  ram[0x0400];

    /* Dual TI SN76489A PSG states (POD) */
    Sn76489State sn1_st;
    Sn76489State sn2_st;

    /* Latch, timing & resampling state */
    uint8_t  sound_latch;
    uint64_t last_main_cycles;
    uint64_t last_psg_z80_cyc;
    uint32_t psg_rem;
    uint8_t  sn1_div;
    int32_t  sn1_last;
    int32_t  sn2_last;
    double   sample_accum;
    double   mix_sum;
    uint32_t mix_cnt;
    float    hp_prev_x;
    float    hp_prev_y;
} MikieAudioSave;

typedef struct MikieAudio {
    uint8_t  rom[0x2000]; /* 06e_n10.bin (8 KB) */
    Z80CPU   snd_cpu;
    Sn76489  sn1; /* AUDIO_XTAL / 8 = 1.7897726 MHz */
    Sn76489  sn2; /* AUDIO_XTAL / 4 = 3.5795452 MHz */

    uint8_t  sound_latch;
    uint64_t last_main_cycles;
    uint64_t last_psg_z80_cyc;
    uint32_t psg_rem;
    uint8_t  sn1_div;
    int32_t  sn1_last;
    int32_t  sn2_last;
    double   sample_accum;
    double   mix_sum;
    uint32_t mix_cnt;
    float    hp_prev_x;
    float    hp_prev_y;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[MIKIE_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[MIKIE_WAVEOUT_BUFS];
    int16_t  wbuf[MIKIE_WAVEOUT_BUFS][MIKIE_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} MikieAudio;

int  mikie_audio_load_roms(MikieAudio *a, const char *rom_dir);
void mikie_audio_reset(MikieAudio *a);
void mikie_audio_latch_w(MikieAudio *a, uint64_t main_cycles, uint8_t val);
void mikie_audio_irq_trigger(MikieAudio *a, uint64_t main_cycles);
void mikie_audio_catchup_ctx(MikieAudio *a, uint64_t main_cycles);
void mikie_audio_save(const MikieAudio *a, MikieAudioSave *out);
void mikie_audio_restore(MikieAudio *a, const MikieAudioSave *in);

int  mikie_audio_open_waveout(MikieAudio *a);
void mikie_audio_close_waveout(MikieAudio *a);
void mikie_audio_clear_buffers_ctx(MikieAudio *a);
void mikie_audio_submit_ctx(MikieAudio *a);

/* Driver-level wrappers bound to the global MikieAudio instance */
void mikie_audio_bind(MikieAudio *a);
int  mikie_audio_open(void);
void mikie_audio_close(void);
void mikie_audio_set_muted(int muted);
int  mikie_audio_is_muted(void);
void mikie_audio_clear_buffers(void);
void mikie_audio_catchup(uint64_t cpu_cycles);
void mikie_audio_submit(void);
void mikie_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* MIKIE_AUDIO_H */

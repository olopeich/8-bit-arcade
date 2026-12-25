#ifndef WBOY_AUDIO_H
#define WBOY_AUDIO_H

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

#define WBOY_AUDIO_RATE      44100
#define WBOY_AUDIO_MAX_BUF   4096
#define WBOY_WAVEOUT_BUFS    8
#define WBOY_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Sound Z80 CPU architectural state */
    Z80Pair  af, bc, de, hl;
    Z80Pair  af2, bc2, de2, hl2;
    Z80Pair  ix, iy;
    uint16_t sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted;
    uint8_t  nmi_pending, irq_pending, ei_delay;
    uint64_t snd_cycles;

    /* 2 KB Sound RAM (0x8000..0x87FF, mirrored across 0x8800..0x9FFF) */
    uint8_t  ram[0x0800];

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
} WboyAudioSave;

typedef struct WboyAudio {
    uint8_t  rom[0x2000]; /* epr-7498.120 (8 KB) */
    Z80CPU   snd_cpu;
    Sn76489  sn1; /* SOUND_CLOCK / 4 = 2.000 MHz (gain 0.40) */
    Sn76489  sn2; /* SOUND_CLOCK / 2 = 4.000 MHz (gain 0.60) */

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
    int16_t  pcm_buf[WBOY_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t snd_nmis;
    uint64_t latch_reads;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[WBOY_WAVEOUT_BUFS];
    int16_t  wbuf[WBOY_WAVEOUT_BUFS][WBOY_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} WboyAudio;

int  wboy_audio_load_roms(WboyAudio *a, const char *rom_dir);
void wboy_audio_reset(WboyAudio *a);
void wboy_audio_latch_w(WboyAudio *a, uint64_t main_cycles, uint8_t val);
void wboy_audio_irq_trigger(WboyAudio *a, uint64_t main_cycles);
void wboy_audio_catchup_ctx(WboyAudio *a, uint64_t main_cycles);
void wboy_audio_save(const WboyAudio *a, WboyAudioSave *out);
void wboy_audio_restore(WboyAudio *a, const WboyAudioSave *in);

int  wboy_audio_open_waveout(WboyAudio *a);
void wboy_audio_close_waveout(WboyAudio *a);
void wboy_audio_clear_buffers_ctx(WboyAudio *a);
void wboy_audio_submit_ctx(WboyAudio *a);

/* Driver-level wrappers bound to the global WboyAudio instance */
void wboy_audio_bind(WboyAudio *a);
int  wboy_audio_open(void);
void wboy_audio_close(void);
void wboy_audio_set_muted(int muted);
int  wboy_audio_is_muted(void);
void wboy_audio_clear_buffers(void);
void wboy_audio_catchup(uint64_t cpu_cycles);
void wboy_audio_submit(void);
void wboy_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* WBOY_AUDIO_H */

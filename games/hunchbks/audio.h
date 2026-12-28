#ifndef HUNCHBKS_AUDIO_H
#define HUNCHBKS_AUDIO_H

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

#define HUNCHBKS_AUDIO_RATE      44100
#define HUNCHBKS_AUDIO_MAX_BUF   4096
#define HUNCHBKS_WAVEOUT_BUFS    8
#define HUNCHBKS_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Sound Z80 CPU architectural state */
    Z80Pair  af, bc, de, hl;
    Z80Pair  af2, bc2, de2, hl2;
    Z80Pair  ix, iy;
    uint16_t sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted;
    uint8_t  nmi_pending, irq_pending, ei_delay;
    uint64_t snd_cycles;

    /* 1 KB Sound RAM (0x8000..0x83FF, mirrored across 0x8000..0x8FFF) */
    uint8_t  ram[0x0400];

    /* Dual AY-3-8910 PSG states */
    AY8910   ay[2];

    /* Latch, PPI1 state, timing & resampling state */
    uint8_t  sound_latch;
    uint8_t  ppi1_b_prev;
    uint8_t  sys_mute;
    uint64_t last_main_cyc;
    uint64_t last_ay_snd_cyc;
    double   sample_accum;
    float    hp_prev_x;
    float    hp_prev_y;
} HunchbksAudioSave;

typedef struct HunchbksAudio {
    uint8_t  snd_rom[0x0800]; /* 11d_snd.bin (2 KB) */
    Z80CPU   snd_cpu;
    AY8910   ay[2];           /* 2 x AY-3-8910 @ 1.78975 MHz (14.318 MHz / 8) */

    uint8_t  sound_latch;
    uint8_t  ppi1_b_prev;
    uint8_t  sys_mute;
    uint64_t last_main_cyc;
    uint64_t last_ay_snd_cyc;
    double   sample_accum;
    float    hp_prev_x;
    float    hp_prev_y;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[HUNCHBKS_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t irq_triggers;
    uint64_t latch_reads;
    uint64_t ay_writes;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[HUNCHBKS_WAVEOUT_BUFS];
    int16_t  wbuf[HUNCHBKS_WAVEOUT_BUFS][HUNCHBKS_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} HunchbksAudio;

int  hunchbks_audio_load_roms(HunchbksAudio *a, const char *rom_dir);
void hunchbks_audio_reset(HunchbksAudio *a);
void hunchbks_audio_set_latch(HunchbksAudio *a, uint64_t main_cyc, uint8_t val);
void hunchbks_audio_irq_trigger(HunchbksAudio *a, uint64_t main_cyc, uint8_t val);
void hunchbks_audio_catchup_ctx(HunchbksAudio *a, uint64_t main_cyc);
void hunchbks_audio_save(const HunchbksAudio *a, HunchbksAudioSave *out);
void hunchbks_audio_restore(HunchbksAudio *a, const HunchbksAudioSave *in);

int  hunchbks_audio_open_waveout(HunchbksAudio *a);
void hunchbks_audio_close_waveout(HunchbksAudio *a);
void hunchbks_audio_clear_buffers_ctx(HunchbksAudio *a);
void hunchbks_audio_submit_ctx(HunchbksAudio *a);

/* Driver-level wrappers bound to the global HunchbksAudio instance */
void hunchbks_audio_bind(HunchbksAudio *a);
int  hunchbks_audio_open(void);
void hunchbks_audio_close(void);
void hunchbks_audio_set_muted(int muted);
int  hunchbks_audio_is_muted(void);
void hunchbks_audio_clear_buffers(void);
void hunchbks_audio_catchup(uint64_t cpu_cycles);
void hunchbks_audio_submit(void);
void hunchbks_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* HUNCHBKS_AUDIO_H */

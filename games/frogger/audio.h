#ifndef FROGGER_AUDIO_H
#define FROGGER_AUDIO_H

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

#define FROGGER_AUDIO_RATE      48000
#define FROGGER_AUDIO_MAX_BUF   4096
#define FROGGER_WAVEOUT_BUFS    8
#define FROGGER_WAVEOUT_SAMPLES 1024

typedef struct {
    Z80Pair  af, bc, de, hl;
    Z80Pair  af2, bc2, de2, hl2;
    Z80Pair  ix, iy;
    uint16_t sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted;
    uint8_t  nmi_pending, irq_pending, ei_delay;
    uint64_t snd_cycles;
    uint8_t  ram[0x0400];

    AY8910   ay;

    uint8_t  sound_latch;
    uint8_t  ppi1_b_prev;
    uint8_t  sys_mute;
    uint8_t  filter_ctl;
    uint64_t last_main_cyc;
    uint64_t last_ay_snd_cyc;
    double   sample_accum;
    float    hp_prev_x;
    float    hp_prev_y;
} FroggerAudioSave;

typedef void (*FroggerAudioCaptureCb)(void *user, const int16_t *samples, int count);

typedef struct {
    uint8_t  snd_rom[0x2000];
    Z80CPU   snd_cpu;
    AY8910   ay;

    uint8_t  sound_latch;
    uint8_t  ppi1_b_prev;
    uint8_t  sys_mute;
    uint8_t  filter_ctl;
    uint64_t last_main_cyc;
    uint64_t last_ay_snd_cyc;
    double   sample_accum;
    float    hp_prev_x;
    float    hp_prev_y;

    int      muted;
    double   speed_ratio;
    double   drc_ratio;
    int      pcm_count;
    int16_t  pcm_buf[FROGGER_AUDIO_MAX_BUF * 2];

    FroggerAudioCaptureCb capture_cb;
    void                 *capture_user;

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
    WAVEHDR  whdr[FROGGER_WAVEOUT_BUFS];
    int16_t  wbuf[FROGGER_WAVEOUT_BUFS][FROGGER_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} FroggerAudio;

void frogger_audio_bind(FroggerAudio *a);
int  frogger_audio_load_roms(FroggerAudio *a, const char *rom_dir);
void frogger_audio_reset(FroggerAudio *a);
void frogger_audio_set_latch(FroggerAudio *a, uint64_t main_cyc, uint8_t val);
void frogger_audio_control_w(FroggerAudio *a, uint64_t main_cyc, uint8_t val);
void frogger_audio_catchup_ctx(FroggerAudio *a, uint64_t main_cyc);
void frogger_audio_save(const FroggerAudio *a, FroggerAudioSave *out);
void frogger_audio_restore(FroggerAudio *a, const FroggerAudioSave *in);
int  frogger_audio_is_open(void);

/* GameDriver callbacks */
int  frogger_audio_open(void);
void frogger_audio_close(void);
void frogger_audio_set_muted(int muted);
int  frogger_audio_is_muted(void);
void frogger_audio_clear_buffers(void);
void frogger_audio_catchup(uint64_t main_cyc);
void frogger_audio_submit(void);
void frogger_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* FROGGER_AUDIO_H */

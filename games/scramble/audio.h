#ifndef SCRAMBLE_AUDIO_H
#define SCRAMBLE_AUDIO_H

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

#define SCRAMBLE_AUDIO_RATE      48000
#define SCRAMBLE_AUDIO_MAX_BUF   4096
#define SCRAMBLE_WAVEOUT_BUFS    8
#define SCRAMBLE_WAVEOUT_SAMPLES 1024

typedef struct {
    Z80Pair  af, bc, de, hl;
    Z80Pair  af2, bc2, de2, hl2;
    Z80Pair  ix, iy;
    uint16_t sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted;
    uint8_t  nmi_pending, irq_pending, ei_delay;
    uint64_t snd_cycles;
    uint8_t  ram[0x0400];

    AY8910   ay[2];

    uint8_t  sound_latch;
    uint8_t  ppi1_b_prev;
    uint8_t  sys_mute;
    uint16_t filter_mask;
    float    flt_cap[6];
    uint64_t last_main_cyc;
    uint64_t last_ay_snd_cyc;
    double   sample_accum;
    float    hp_prev_x;
    float    hp_prev_y;
} ScrambleAudioSave;

typedef void (*ScrambleAudioCaptureCb)(void *user, const int16_t *samples, int count);

typedef struct {
    uint8_t  snd_rom[0x2000];
    Z80CPU   snd_cpu;
    AY8910   ay[2];

    uint8_t  sound_latch;
    uint8_t  ppi1_b_prev;
    uint8_t  sys_mute;
    uint16_t filter_mask;
    float    flt_cap[6];
    uint64_t last_main_cyc;
    uint64_t last_ay_snd_cyc;
    double   sample_accum;
    float    hp_prev_x;
    float    hp_prev_y;

    int      muted;
    double   speed_ratio;
    double   drc_ratio;
    int      pcm_count;
    int16_t  pcm_buf[SCRAMBLE_AUDIO_MAX_BUF * 2];

    ScrambleAudioCaptureCb capture_cb;
    void                  *capture_user;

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
    WAVEHDR  whdr[SCRAMBLE_WAVEOUT_BUFS];
    int16_t  wbuf[SCRAMBLE_WAVEOUT_BUFS][SCRAMBLE_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} ScrambleAudio;

void scramble_audio_bind(ScrambleAudio *a);
int  scramble_audio_load_roms(ScrambleAudio *a, const char *rom_dir);
void scramble_audio_reset(ScrambleAudio *a);
void scramble_audio_set_latch(ScrambleAudio *a, uint64_t main_cyc, uint8_t val);
void scramble_audio_control_w(ScrambleAudio *a, uint64_t main_cyc, uint8_t val);
void scramble_audio_catchup_ctx(ScrambleAudio *a, uint64_t main_cyc);
void scramble_audio_save(const ScrambleAudio *a, ScrambleAudioSave *out);
void scramble_audio_restore(ScrambleAudio *a, const ScrambleAudioSave *in);
int  scramble_audio_is_open(void);

/* GameDriver callbacks */
int  scramble_audio_open(void);
void scramble_audio_close(void);
void scramble_audio_set_muted(int muted);
int  scramble_audio_is_muted(void);
void scramble_audio_clear_buffers(void);
void scramble_audio_catchup(uint64_t main_cyc);
void scramble_audio_submit(void);
void scramble_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* SCRAMBLE_AUDIO_H */

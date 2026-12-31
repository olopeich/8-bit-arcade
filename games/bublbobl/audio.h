#ifndef BUBLBOBL_AUDIO_H
#define BUBLBOBL_AUDIO_H

#include "cpurt.h"
#include "ym2203.h"
#include "ym3526.h"

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#define BUBLBOBL_AUDIO_RATE      48000
#define BUBLBOBL_AUDIO_MAX_BUF   4096
#define BUBLBOBL_WAVEOUT_BUFS    12
#define BUBLBOBL_WAVEOUT_SAMPLES 1024

typedef struct {
    Z80CPU   snd_cpu;
    uint8_t  rom[0x8000];
    Ym2203   ym2203;
    Ym3526   ym3526;

    /* Bidirectional sound latches & semaphores (MAME generic_latch_8) */
    uint8_t  main_to_sound;
    uint8_t  sound_to_main;
    uint8_t  main_to_sound_pending;
    uint8_t  sound_to_main_pending;
    uint8_t  sound_nmi_enable;
    uint8_t  sound_nmi_prev;
    uint8_t  sreset_old;
    uint8_t  reset_asserted;
    uint8_t  prev_irq;

    /* Clocks & timing */
    uint64_t last_main_cycles;
    double   next_ym3526_cyc;
    double   next_sample_cyc;
    int16_t  ym3526_last;

    /* Output filtering & PCM buffer */
    float    hp_prev_x;
    float    hp_prev_y;
    int16_t  pcm_buf[BUBLBOBL_AUDIO_MAX_BUF * 2];
    int      pcm_count;
    int      muted;
    double   speed_ratio;
    double   drc_ratio;

    /* Diagnostics */
    uint64_t snd_nmis;
    uint64_t snd_irqs;
    uint64_t ym2203_writes;
    uint64_t ym3526_writes;
    uint64_t main_cmds;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    HWAVEOUT hwo;
    WAVEHDR  whdr[BUBLBOBL_WAVEOUT_BUFS];
    int16_t  wbuf[BUBLBOBL_WAVEOUT_BUFS][BUBLBOBL_WAVEOUT_SAMPLES * 2];
    int      wpos;
    int      waveout_open;
#endif
} BublboblAudio;

/* Pure-POD savestate snapshot for audio subsystem */
typedef struct {
    uint16_t af, bc, de, hl;
    uint16_t af2, bc2, de2, hl2;
    uint16_t ix, iy, sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted;
    uint8_t  nmi_pending, irq_pending, ei_delay, pad0;
    uint64_t snd_cycles;
    uint8_t  ram[0x1000];

    Ym2203   ym2203;
    Ym3526   ym3526;

    uint8_t  main_to_sound;
    uint8_t  sound_to_main;
    uint8_t  main_to_sound_pending;
    uint8_t  sound_to_main_pending;
    uint8_t  sound_nmi_enable;
    uint8_t  sound_nmi_prev;
    uint8_t  sreset_old;
    uint8_t  reset_asserted;
    uint8_t  prev_irq;
    uint8_t  pad1[3];

    uint64_t last_main_cycles;
    double   next_ym3526_cyc;
    double   next_sample_cyc;
    int16_t  ym3526_last;
    int16_t  pad2;
    float    hp_prev_x;
    float    hp_prev_y;
} BublboblAudioSave;

void    bublbobl_audio_bind(BublboblAudio *a);
int     bublbobl_audio_load_roms(BublboblAudio *a, const char *rom_dir);
void    bublbobl_audio_reset(BublboblAudio *a);

void    bublbobl_audio_catchup_ctx(BublboblAudio *a, uint64_t main_cycles);
uint8_t bublbobl_audio_main_read_latch(BublboblAudio *a, uint64_t main_cycles);
void    bublbobl_audio_main_write_latch(BublboblAudio *a, uint64_t main_cycles, uint8_t val);
uint8_t bublbobl_audio_semaphores_r(BublboblAudio *a, uint64_t main_cycles);
void    bublbobl_audio_reset_w(BublboblAudio *a, uint64_t main_cycles, int asserted);

void    bublbobl_audio_save(const BublboblAudio *a, BublboblAudioSave *out);
void    bublbobl_audio_restore(BublboblAudio *a, const BublboblAudioSave *in);

int     bublbobl_audio_open(void);
void    bublbobl_audio_close(void);
void    bublbobl_audio_clear_buffers(void);
void    bublbobl_audio_submit(void);
void    bublbobl_audio_set_muted(int muted);
int     bublbobl_audio_is_muted(void);
void    bublbobl_audio_catchup(uint64_t main_cycles);
void    bublbobl_audio_set_speed(double r);

#endif /* BUBLBOBL_AUDIO_H */

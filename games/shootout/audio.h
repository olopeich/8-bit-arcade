#ifndef SHOOTOUT_AUDIO_H
#define SHOOTOUT_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "m6502rt.h"
#include "ym2203.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SHOOTOUT_AUDIO_RATE      44100
#define SHOOTOUT_AUDIO_MAX_BUF   4096
#define SHOOTOUT_WAVEOUT_BUFS    8
#define SHOOTOUT_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Sound MOS 6502 CPU architectural state */
    uint8_t  a, x, y, sp, p;
    uint16_t pc;
    uint8_t  nmi_line, nmi_pending, irq_line;
    uint64_t snd_cycles;

    /* 2 KB Sound RAM (0x0000..0x07FF) */
    uint8_t  ram[0x0800];

    /* 1x Yamaha YM2203 OPN */
    Ym2203   ym;

    /* Latch & timing state */
    uint8_t  sound_latch;
    uint8_t  prev_irq;
    uint64_t last_main_cycles;
    double   next_sample_cyc;
    float    hp_prev_x;
    float    hp_prev_y;
} ShootoutAudioSave;

typedef struct ShootoutAudio {
    uint8_t  rom[0x4000]; /* cu09.j1 (16 KB mapped at 0xC000..0xFFFF) */
    M6502CPU snd_cpu;
    Ym2203   ym;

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
    int16_t  pcm_buf[SHOOTOUT_AUDIO_MAX_BUF * 2];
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
    WAVEHDR  whdr[SHOOTOUT_WAVEOUT_BUFS];
    int16_t  wbuf[SHOOTOUT_WAVEOUT_BUFS][SHOOTOUT_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} ShootoutAudio;

void shootout_audio_bind(ShootoutAudio *a);
int  shootout_audio_load_roms(ShootoutAudio *a, const char *rom_dir);
void shootout_audio_reset(ShootoutAudio *a);
void shootout_audio_catchup_ctx(ShootoutAudio *a, uint64_t main_cycles);
void shootout_audio_command_w(ShootoutAudio *a, uint64_t main_cycles, uint8_t val);

void shootout_audio_save(const ShootoutAudio *a, ShootoutAudioSave *out);
void shootout_audio_restore(ShootoutAudio *a, const ShootoutAudioSave *in);

int  shootout_audio_open_waveout(ShootoutAudio *a);
void shootout_audio_close_waveout(ShootoutAudio *a);
void shootout_audio_clear_buffers_ctx(ShootoutAudio *a);
void shootout_audio_submit_ctx(ShootoutAudio *a);

/* GameDriver callbacks */
int  shootout_audio_open(void);
void shootout_audio_close(void);
void shootout_audio_set_muted(int muted);
int  shootout_audio_is_muted(void);
void shootout_audio_clear_buffers(void);
void shootout_audio_catchup(uint64_t main_cycles);
void shootout_audio_submit(void);
void shootout_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* SHOOTOUT_AUDIO_H */

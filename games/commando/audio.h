#ifndef COMMANDO_AUDIO_H
#define COMMANDO_AUDIO_H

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

#define COMMANDO_AUDIO_RATE      44100
#define COMMANDO_AUDIO_MAX_BUF   4096
#define COMMANDO_WAVEOUT_BUFS    8
#define COMMANDO_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Sound Z80 CPU architectural state */
    Z80Pair  af, bc, de, hl;
    Z80Pair  af2, bc2, de2, hl2;
    Z80Pair  ix, iy;
    uint16_t sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted;
    uint8_t  irq_pending, ei_delay;
    uint64_t snd_cycles;

    /* 2 KB Sound RAM (0x4000..0x47FF) */
    uint8_t  ram[0x0800];

    /* Dual YM2203 OPN chips */
    Ym2203   ym[2];

    /* Latch, reset & resampling state */
    uint8_t  sound_latch;
    uint8_t  reset_asserted;
    uint64_t last_main_cycles;
    uint64_t last_ym_z80_cyc;
    double   sample_accum;
    float    hp_prev_x;
    float    hp_prev_y;
} CommandoAudioSave;

typedef struct {
    uint8_t  rom[0x4000]; /* cm02.9f (16 KB) */
    Z80CPU   snd_cpu;
    Ym2203   ym[2];

    uint8_t  sound_latch;
    uint8_t  reset_asserted;
    uint64_t last_main_cycles;
    uint64_t last_ym_z80_cyc;
    double   sample_accum;
    float    hp_prev_x;
    float    hp_prev_y;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[COMMANDO_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[COMMANDO_WAVEOUT_BUFS];
    int16_t  wbuf[COMMANDO_WAVEOUT_BUFS][COMMANDO_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} CommandoAudio;

int  commando_audio_load_roms(CommandoAudio *a, const char *rom_dir);
void commando_audio_reset(CommandoAudio *a);
void commando_audio_latch_w(CommandoAudio *a, uint64_t main_cycles, uint8_t val);
void commando_audio_reset_line(CommandoAudio *a, uint64_t main_cycles, int asserted);
void commando_audio_irq(CommandoAudio *a, uint64_t main_cycles);
void commando_audio_catchup_ctx(CommandoAudio *a, uint64_t main_cycles);
void commando_audio_save(const CommandoAudio *a, CommandoAudioSave *out);
void commando_audio_restore(CommandoAudio *a, const CommandoAudioSave *in);

int  commando_audio_open_waveout(CommandoAudio *a);
void commando_audio_close_waveout(CommandoAudio *a);
void commando_audio_clear_buffers_ctx(CommandoAudio *a);
void commando_audio_submit_ctx(CommandoAudio *a);

/* Driver-level wrappers bound to the global CommandoAudio instance */
void commando_audio_bind(CommandoAudio *a);
int  commando_audio_open(void);
void commando_audio_close(void);
void commando_audio_set_muted(int muted);
int  commando_audio_is_muted(void);
void commando_audio_clear_buffers(void);
void commando_audio_catchup(uint64_t cpu_cycles);
void commando_audio_submit(void);
void commando_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* COMMANDO_AUDIO_H */

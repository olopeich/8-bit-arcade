#ifndef IRONHORS_AUDIO_H
#define IRONHORS_AUDIO_H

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

#define IRONHORS_AUDIO_RATE      44100
#define IRONHORS_AUDIO_MAX_BUF   4096
#define IRONHORS_WAVEOUT_BUFS    8
#define IRONHORS_WAVEOUT_SAMPLES 1024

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

    /* Single YM2203 OPN chip */
    Ym2203   ym;

    /* Discrete RC filter state + latch + resampling */
    uint8_t  sound_latch;
    uint64_t last_main_cycles;
    uint64_t last_ym_z80_cyc;
    double   sample_accum;
    float    lp_ssg[3];
    float    lp_fm;
    float    hp_prev_x;
    float    hp_prev_y;
} IronhorsAudioSave;

typedef struct IronhorsAudio {
    uint8_t  rom[0x4000]; /* 10c_h01.bin (16 KB) */
    Z80CPU   snd_cpu;
    Ym2203   ym;

    uint8_t  sound_latch;
    uint64_t last_main_cycles;
    uint64_t last_ym_z80_cyc;
    double   sample_accum;
    float    lp_ssg[3];
    float    lp_fm;
    float    hp_prev_x;
    float    hp_prev_y;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[IRONHORS_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[IRONHORS_WAVEOUT_BUFS];
    int16_t  wbuf[IRONHORS_WAVEOUT_BUFS][IRONHORS_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} IronhorsAudio;

int  ironhors_audio_load_roms(IronhorsAudio *a, const char *rom_dir);
void ironhors_audio_reset(IronhorsAudio *a);
void ironhors_audio_latch_w(IronhorsAudio *a, uint64_t main_cycles, uint8_t val);
void ironhors_audio_irq_trigger(IronhorsAudio *a, uint64_t main_cycles);
void ironhors_audio_catchup_ctx(IronhorsAudio *a, uint64_t main_cycles);
void ironhors_audio_save(const IronhorsAudio *a, IronhorsAudioSave *out);
void ironhors_audio_restore(IronhorsAudio *a, const IronhorsAudioSave *in);

int  ironhors_audio_open_waveout(IronhorsAudio *a);
void ironhors_audio_close_waveout(IronhorsAudio *a);
void ironhors_audio_clear_buffers_ctx(IronhorsAudio *a);
void ironhors_audio_submit_ctx(IronhorsAudio *a);

/* Driver-level wrappers bound to the global IronhorsAudio instance */
void ironhors_audio_bind(IronhorsAudio *a);
int  ironhors_audio_open(void);
void ironhors_audio_close(void);
void ironhors_audio_set_muted(int muted);
int  ironhors_audio_is_muted(void);
void ironhors_audio_clear_buffers(void);
void ironhors_audio_catchup(uint64_t cpu_cycles);
void ironhors_audio_submit(void);
void ironhors_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* IRONHORS_AUDIO_H */

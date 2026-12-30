#ifndef RYGAR_AUDIO_H
#define RYGAR_AUDIO_H

#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#endif

#include "cpurt.h"
#include "ym3526.h"
#include "msm5205.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RYGAR_AUDIO_RATE        44100
#define RYGAR_AUDIO_MAX_BUF     4096
#define RYGAR_WAVEOUT_BUFS      16
#define RYGAR_WAVEOUT_SAMPLES   1024

typedef struct {
    Z80Pair  af, bc, de, hl;
    Z80Pair  af2, bc2, de2, hl2;
    Z80Pair  ix, iy;
    uint16_t sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted;
    uint8_t  irq_pending, nmi_pending, ei_delay;
    uint64_t snd_cycles;
    uint8_t  ram[0x0800];
    Ym3526   ym;
    MSM5205  msm;
    uint8_t  sound_latch;
    uint8_t  latch_pending;
    uint8_t  prev_irq;
    uint8_t  adpcm_end;
    uint16_t adpcm_pos;
    uint8_t  adpcm_toggle;
    uint8_t  adpcm_enabled;
    uint8_t  adpcm_vol;
    uint64_t last_main_cycles;
    double   next_ym_cyc;
    double   next_vck_cyc;
    double   next_sample_cyc;
    int16_t  ym_last;
    float    hp_prev_x;
    float    hp_prev_y;
} RygarAudioSave;

typedef struct {
    uint8_t  rom[0x2000];       /* cpu_4h.bin (8 KB sound Z80) */
    uint8_t  adpcm_rom[0x4000]; /* cpu_1f.bin (16 KB MSM5205 ADPCM) */
    Z80CPU   snd_cpu;
    Ym3526   ym;
    MSM5205  msm;

    uint8_t  sound_latch;
    uint8_t  latch_pending;
    uint8_t  prev_irq;

    /* Hardware ADPCM streamer (MAME tecmo.cpp:419-443) */
    uint8_t  adpcm_end;
    uint16_t adpcm_pos;
    uint8_t  adpcm_toggle;
    uint8_t  adpcm_enabled;
    uint8_t  adpcm_vol;

    uint64_t last_main_cycles;
    double   next_ym_cyc;
    double   next_vck_cyc;
    double   next_sample_cyc;
    int16_t  ym_last;

    float    hp_prev_x;
    float    hp_prev_y;

    int      enabled;
    int      muted;
    double   speed_ratio;
    double   drc_ratio;

    int16_t  pcm_buf[RYGAR_AUDIO_MAX_BUF * 2];
    int      pcm_count;

    /* Diagnostics */
    uint64_t snd_nmis;
    uint64_t snd_irqs;
    uint64_t ym_writes;
    uint64_t adpcm_starts;
    uint64_t adpcm_steps;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    HWAVEOUT hwo;
    WAVEHDR  whdr[RYGAR_WAVEOUT_BUFS];
    int16_t  wbuf[RYGAR_WAVEOUT_BUFS][RYGAR_WAVEOUT_SAMPLES * 2];
    int      wpos;
    int      waveout_open;
#endif
} RygarAudio;

void rygar_audio_bind(RygarAudio *a);
int  rygar_audio_load_roms(RygarAudio *a, const char *rom_dir);
void rygar_audio_reset(RygarAudio *a);
void rygar_audio_latch_w(RygarAudio *a, uint64_t main_cycles, uint8_t val);
void rygar_audio_catchup_ctx(RygarAudio *a, uint64_t main_cycles);
void rygar_audio_save(const RygarAudio *a, RygarAudioSave *out);
void rygar_audio_restore(RygarAudio *a, const RygarAudioSave *in);

int  rygar_audio_open_waveout(RygarAudio *a);
void rygar_audio_close_waveout(RygarAudio *a);
void rygar_audio_clear_buffers_ctx(RygarAudio *a);
void rygar_audio_submit_ctx(RygarAudio *a);

/* GameDriver callbacks */
int  rygar_audio_open(void);
void rygar_audio_close(void);
void rygar_audio_set_muted(int muted);
int  rygar_audio_is_muted(void);
void rygar_audio_clear_buffers(void);
void rygar_audio_catchup(uint64_t main_cycles);
void rygar_audio_submit(void);
void rygar_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* RYGAR_AUDIO_H */

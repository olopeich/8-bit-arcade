#ifndef DDRAGON2_AUDIO_H
#define DDRAGON2_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "cpurt.h"
#include "ym2151.h"
#include "okim6295.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DDRAGON2_AUDIO_RATE      44100
#define DDRAGON2_AUDIO_MAX_BUF   4096
#define DDRAGON2_WAVEOUT_BUFS    8
#define DDRAGON2_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Sound Z80 architectural state */
    Z80Pair  af, bc, de, hl;
    Z80Pair  af2, bc2, de2, hl2;
    Z80Pair  ix, iy;
    uint16_t sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted;
    uint8_t  nmi_pending, irq_pending;
    uint16_t irq_vec;
    uint8_t  ei_delay, pad0;
    uint64_t snd_cycles;

    /* 2 KB sound RAM (0x8000..0x87FF) */
    uint8_t  ram[0x0800];

    /* YM2151 OPM + OKI MSM6295 */
    Ym2151   ym;
    OkiM6295 oki;

    /* Latch, resampling & DC-blocker state */
    uint8_t  sound_latch;
    uint8_t  prev_irq;
    uint8_t  pad1[2];
    uint64_t last_main_cycles;
    double   next_sample_cyc;
    float    hp_prev_x;
    float    hp_prev_y;
} Ddragon2AudioSave;

typedef struct Ddragon2Audio {
    uint8_t  rom[0x8000];              /* 26ad-0.bin (32 KB @ 0x0000..0x7FFF) */
    uint8_t  oki_rom[OKIM6295_ROM_SIZE]; /* 26j6-0.bin + 26j7-0.bin (256 KB) */
    Z80CPU   snd_cpu;
    Ym2151   ym;
    OkiM6295 oki;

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
    int16_t  pcm_buf[DDRAGON2_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t snd_nmis;
    uint64_t snd_irqs;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[DDRAGON2_WAVEOUT_BUFS];
    int16_t  wbuf[DDRAGON2_WAVEOUT_BUFS][DDRAGON2_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} Ddragon2Audio;

int  ddragon2_audio_load_roms(Ddragon2Audio *a, const char *rom_dir);
void ddragon2_audio_bind(Ddragon2Audio *a);
void ddragon2_audio_reset(Ddragon2Audio *a);
int  ddragon2_audio_open(void);
void ddragon2_audio_close(void);
void ddragon2_audio_set_muted(int muted);
int  ddragon2_audio_is_muted(void);
void ddragon2_audio_clear_buffers(void);
void ddragon2_audio_catchup(uint64_t main_cycles);
void ddragon2_audio_catchup_ctx(Ddragon2Audio *a, uint64_t main_cycles);
void ddragon2_audio_submit(void);
void ddragon2_audio_set_speed(double ratio);
void ddragon2_audio_write_latch(Ddragon2Audio *a, uint8_t val, uint64_t main_cycles);
void ddragon2_audio_save(const Ddragon2Audio *a, Ddragon2AudioSave *out);
void ddragon2_audio_load(Ddragon2Audio *a, const Ddragon2AudioSave *in);

#ifdef __cplusplus
}
#endif

#endif /* DDRAGON2_AUDIO_H */

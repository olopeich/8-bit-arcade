#ifndef DDRAGON_AUDIO_H
#define DDRAGON_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "m6809rt.h"
#include "ym2151.h"
#include "msm5205.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DDRAGON_AUDIO_RATE      44100
#define DDRAGON_AUDIO_MAX_BUF   4096
#define DDRAGON_WAVEOUT_BUFS    8
#define DDRAGON_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Sound MC6809 architectural state */
    M6809Pair d;
    uint16_t  x, y, u, s, pc;
    uint8_t   dp, cc;
    uint8_t   irq_line, irq_hold, firq_line, nmi_line, nmi_asserted;
    uint8_t   lds_encountered, sync_wait, cwai_wait;
    uint64_t  snd_cycles;

    /* 4 KB sound RAM (0x0000..0x0FFF) */
    uint8_t   ram[0x1000];

    /* YM2151 OPM + dual MSM5205 ADPCM */
    Ym2151    ym;
    MSM5205   adpcm[2];
    uint32_t  adpcm_pos[2];
    uint32_t  adpcm_end[2];
    uint8_t   adpcm_idle[2];
    uint8_t   pad0[2];
    int16_t   adpcm_data[2];

    /* Latch, resampling & DC-blocker state */
    uint8_t   sound_latch;
    uint8_t   pad1[3];
    uint64_t  last_main_cycles;
    double    next_sample_cyc;
    double    next_vck_cyc;
    float     hp_prev_x;
    float     hp_prev_y;
} DdragonAudioSave;

typedef struct DdragonAudio {
    uint8_t  rom[0x8000];          /* 21j-0-1 (32 KB @ 0x8000..0xFFFF) */
    uint8_t  adpcm_rom[2][0x10000];/* 21j-6, 21j-7 (64 KB each) */
    M6809CPU snd_cpu;
    Ym2151   ym;
    MSM5205  adpcm[2];

    uint32_t adpcm_pos[2];
    uint32_t adpcm_end[2];
    uint8_t  adpcm_idle[2];
    int16_t  adpcm_data[2];

    uint8_t  sound_latch;
    uint8_t  prev_firq;
    uint64_t last_main_cycles;
    double   next_sample_cyc;
    double   next_vck_cyc;
    float    hp_prev_x;
    float    hp_prev_y;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[DDRAGON_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t snd_firqs;
    uint64_t snd_missing;
    uint64_t adpcm_starts;
    uint64_t adpcm_steps;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[DDRAGON_WAVEOUT_BUFS];
    int16_t  wbuf[DDRAGON_WAVEOUT_BUFS][DDRAGON_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} DdragonAudio;

int  ddragon_audio_load_roms(DdragonAudio *a, const char *rom_dir);
void ddragon_audio_bind(DdragonAudio *a);
void ddragon_audio_reset(DdragonAudio *a);
int  ddragon_audio_open(void);
void ddragon_audio_close(void);
void ddragon_audio_set_muted(int muted);
int  ddragon_audio_is_muted(void);
void ddragon_audio_clear_buffers(void);
void ddragon_audio_catchup(uint64_t main_cycles);
void ddragon_audio_catchup_ctx(DdragonAudio *a, uint64_t main_cycles);
void ddragon_audio_submit(void);
void ddragon_audio_set_speed(double ratio);
void ddragon_audio_write_latch(DdragonAudio *a, uint8_t val, uint64_t main_cycles);
void ddragon_audio_save(const DdragonAudio *a, DdragonAudioSave *out);
void ddragon_audio_load(DdragonAudio *a, const DdragonAudioSave *in);

#ifdef __cplusplus
}
#endif

#endif /* DDRAGON_AUDIO_H */

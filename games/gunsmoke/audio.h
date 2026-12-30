#ifndef GUNSMOKE_AUDIO_H
#define GUNSMOKE_AUDIO_H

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

#define GUNSMOKE_AUDIO_RATE      44100
#define GUNSMOKE_AUDIO_MAX_BUF   4096
#define GUNSMOKE_WAVEOUT_BUFS    8
#define GUNSMOKE_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Sound Z80 CPU architectural state */
    Z80Pair  af, bc, de, hl;
    Z80Pair  af2, bc2, de2, hl2;
    Z80Pair  ix, iy;
    uint16_t sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted;
    uint8_t  irq_pending, ei_delay;
    uint64_t snd_cycles;

    /* 2 KB Sound RAM (0xC000..0xC7FF) */
    uint8_t  ram[0x0800];

    /* Dual YM2203 OPN chips */
    Ym2203   ym[2];

    /* Latch & resampling state */
    uint8_t  sound_latch;
    uint8_t  pad0[3];
    uint64_t last_main_cycles;
    uint64_t last_ym_z80_cyc;
    double   sample_accum;
    float    hp_prev_x;
    float    hp_prev_y;
} GunsmokeAudioSave;

typedef struct {
    uint8_t  rom[0x8000]; /* gs02.14h (32 KB) */
    Z80CPU   snd_cpu;
    Ym2203   ym[2];

    uint8_t  sound_latch;
    uint64_t last_main_cycles;
    uint64_t last_ym_z80_cyc;
    double   sample_accum;
    float    hp_prev_x;
    float    hp_prev_y;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[GUNSMOKE_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Optional offline WAV capture buffer */
    int16_t *cap_buf;
    size_t   cap_len;
    size_t   cap_cap;

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t snd_missing;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[GUNSMOKE_WAVEOUT_BUFS];
    int16_t  wbuf[GUNSMOKE_WAVEOUT_BUFS][GUNSMOKE_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} GunsmokeAudio;

int  gunsmoke_audio_load_roms(GunsmokeAudio *a, const char *rom_dir);
void gunsmoke_audio_reset(GunsmokeAudio *a);
void gunsmoke_audio_latch_w(GunsmokeAudio *a, uint64_t main_cycles, uint8_t val);
void gunsmoke_audio_irq(GunsmokeAudio *a, uint64_t main_cycles);
void gunsmoke_audio_catchup_ctx(GunsmokeAudio *a, uint64_t main_cycles);
void gunsmoke_audio_save(const GunsmokeAudio *a, GunsmokeAudioSave *out);
void gunsmoke_audio_restore(GunsmokeAudio *a, const GunsmokeAudioSave *in);

int  gunsmoke_audio_open_waveout(GunsmokeAudio *a);
void gunsmoke_audio_close_waveout(GunsmokeAudio *a);
void gunsmoke_audio_clear_buffers_ctx(GunsmokeAudio *a);
void gunsmoke_audio_submit_ctx(GunsmokeAudio *a);

/* Driver-level wrappers bound to the global GunsmokeAudio instance */
void gunsmoke_audio_bind(GunsmokeAudio *a);
int  gunsmoke_audio_open(void);
void gunsmoke_audio_close(void);
void gunsmoke_audio_set_muted(int muted);
int  gunsmoke_audio_is_muted(void);
void gunsmoke_audio_clear_buffers(void);
void gunsmoke_audio_catchup(uint64_t cpu_cycles);
void gunsmoke_audio_submit(void);
void gunsmoke_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* GUNSMOKE_AUDIO_H */

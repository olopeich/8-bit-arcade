#ifndef VIGILANT_AUDIO_H
#define VIGILANT_AUDIO_H

#include <stdint.h>
#include "cpurt.h"
#include "ym2151.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define VIGILANT_AUDIO_RATE       48000
#define VIGILANT_AUDIO_MAX_BUF    4096
#define VIGILANT_WAVEOUT_BUFS     8
#define VIGILANT_WAVEOUT_SAMPLES  1024

typedef struct {
    Z80Pair  af, bc, de, hl;
    Z80Pair  af2, bc2, de2, hl2;
    Z80Pair  ix, iy;
    uint16_t sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted, nmi_pending, irq_pending, ei_delay;
    uint16_t irq_vec;
    uint64_t snd_cycles;
    uint8_t  ram[0x1000];

    Ym2151   ym;
    uint16_t sample_addr;
    float    dac_sample;
    uint8_t  sound_latch;
    uint8_t  latch_irq;

    uint64_t last_main_cycles;
    uint64_t last_chip_cyc;
    double   sample_accum;
    double   next_nmi_cyc;
    float    hp_prev_x_l, hp_prev_y_l;
    float    hp_prev_x_r, hp_prev_y_r;
} VigilantAudioSave;

typedef struct {
    uint8_t  snd_rom[0xF000];
    uint8_t  sample_rom[0x10000];
    Z80CPU   snd_cpu;
    Ym2151   ym;

    uint16_t sample_addr;
    float    dac_sample;
    uint8_t  sound_latch;
    uint8_t  latch_irq;

    uint64_t last_main_cycles;
    uint64_t last_chip_cyc;
    double   sample_accum;
    double   next_nmi_cyc;
    double   speed_ratio;
    double   drc_ratio;

    float    hp_prev_x_l, hp_prev_y_l;
    float    hp_prev_x_r, hp_prev_y_r;

    int16_t  pcm_buf[VIGILANT_AUDIO_MAX_BUF * 2];
    int      pcm_count;

    int      muted;

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t snd_nmis;
    uint64_t snd_missing;
    uint64_t latch_rd;
    uint64_t latch_ack;
    uint64_t dac_wr;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    HWAVEOUT hwo;
    WAVEHDR  whdr[VIGILANT_WAVEOUT_BUFS];
    int16_t  wbuf[VIGILANT_WAVEOUT_BUFS][VIGILANT_WAVEOUT_SAMPLES * 2];
    int      wpos;
    int      waveout_open;
#endif
} VigilantAudio;

void vigilant_audio_bind(VigilantAudio *a);
int  vigilant_audio_load_roms(VigilantAudio *a, const char *rom_dir);
void vigilant_audio_reset(VigilantAudio *a);
void vigilant_audio_cmd_w(VigilantAudio *a, uint64_t main_cycles, uint8_t val);
void vigilant_audio_catchup_ctx(VigilantAudio *a, uint64_t main_cycles);
void vigilant_audio_save(const VigilantAudio *a, VigilantAudioSave *out);
void vigilant_audio_restore(VigilantAudio *a, const VigilantAudioSave *in);

/* GameDriver callbacks */
int  vigilant_audio_open(void);
void vigilant_audio_close(void);
void vigilant_audio_set_muted(int muted);
int  vigilant_audio_is_muted(void);
void vigilant_audio_clear_buffers(void);
void vigilant_audio_catchup(uint64_t main_cycles);
void vigilant_audio_submit(void);
void vigilant_audio_set_speed(double speed_ratio);

#ifdef __cplusplus
}
#endif

#endif /* VIGILANT_AUDIO_H */

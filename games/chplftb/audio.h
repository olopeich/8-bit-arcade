#ifndef CHPLFTB_AUDIO_H
#define CHPLFTB_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "cpurt.h"
#include "sn76489.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CHPLFTB_AUDIO_RATE      44100
#define CHPLFTB_AUDIO_MAX_BUF   4096
#define CHPLFTB_WAVEOUT_BUFS    8
#define CHPLFTB_WAVEOUT_SAMPLES 1024

typedef void (*ChplftbAckCb)(void *user);

typedef struct {
    /* Sound Z80 CPU architectural state */
    Z80Pair  af, bc, de, hl;
    Z80Pair  af2, bc2, de2, hl2;
    Z80Pair  ix, iy;
    uint16_t sp, pc;
    uint8_t  i, r, iff1, iff2, im, halted;
    uint8_t  nmi_pending, irq_pending, ei_delay;
    uint64_t snd_cycles;

    /* 2 KB Sound RAM (0x8000..0x87FF, mirrored across 0x8800..0x9FFF) */
    uint8_t  ram[0x0800];

    /* Dual TI SN76489A PSG states (POD) */
    Sn76489State sn1_st;
    Sn76489State sn2_st;

    /* Latch, mute, timing & resampling state */
    uint8_t  sound_latch;
    uint8_t  hw_mute;
    uint64_t last_main_cycles;
    uint64_t last_psg_z80_cyc;
    uint32_t psg_rem;
    uint8_t  sn1_div;
    int32_t  sn1_last;
    int32_t  sn2_last;
    double   sample_accum;
    double   mix_sum;
    uint32_t mix_cnt;
    float    hp_prev_x;
    float    hp_prev_y;
} ChplftbAudioSave;

typedef struct ChplftbAudio {
    uint8_t  rom[0x8000]; /* epr-7130.126 (32 KB) */
    Z80CPU   snd_cpu;
    Sn76489  sn1; /* SOUND_CLOCK / 4 = 2.000 MHz (gain 0.40) */
    Sn76489  sn2; /* SOUND_CLOCK / 2 = 4.000 MHz (gain 0.60) */

    uint8_t  sound_latch;
    uint8_t  hw_mute;
    uint64_t last_main_cycles;
    uint64_t last_psg_z80_cyc;
    uint32_t psg_rem;
    uint8_t  sn1_div;
    int32_t  sn1_last;
    int32_t  sn2_last;
    double   sample_accum;
    double   mix_sum;
    uint32_t mix_cnt;
    float    hp_prev_x;
    float    hp_prev_y;

    ChplftbAckCb on_ack;
    void        *ack_user;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[CHPLFTB_AUDIO_MAX_BUF * 2];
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
    WAVEHDR  whdr[CHPLFTB_WAVEOUT_BUFS];
    int16_t  wbuf[CHPLFTB_WAVEOUT_BUFS][CHPLFTB_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} ChplftbAudio;

int  chplftb_audio_load_roms(ChplftbAudio *a, const char *rom_dir);
void chplftb_audio_reset(ChplftbAudio *a);
void chplftb_audio_set_ack_cb(ChplftbAudio *a, ChplftbAckCb cb, void *user);
void chplftb_audio_set_hw_mute(ChplftbAudio *a, uint64_t main_cycles, uint8_t mute);
void chplftb_audio_latch_w(ChplftbAudio *a, uint64_t main_cycles, uint8_t val);
void chplftb_audio_irq_trigger(ChplftbAudio *a, uint64_t main_cycles);
void chplftb_audio_catchup_ctx(ChplftbAudio *a, uint64_t main_cycles);
void chplftb_audio_save(const ChplftbAudio *a, ChplftbAudioSave *out);
void chplftb_audio_restore(ChplftbAudio *a, const ChplftbAudioSave *in);

int  chplftb_audio_open_waveout(ChplftbAudio *a);
void chplftb_audio_close_waveout(ChplftbAudio *a);
void chplftb_audio_clear_buffers_ctx(ChplftbAudio *a);
void chplftb_audio_submit_ctx(ChplftbAudio *a);

/* Driver-level wrappers bound to the global ChplftbAudio instance */
void chplftb_audio_bind(ChplftbAudio *a);
int  chplftb_audio_open(void);
void chplftb_audio_close(void);
void chplftb_audio_set_muted(int muted);
int  chplftb_audio_is_muted(void);
void chplftb_audio_clear_buffers(void);
void chplftb_audio_catchup(uint64_t cpu_cycles);
void chplftb_audio_submit(void);
void chplftb_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* CHPLFTB_AUDIO_H */

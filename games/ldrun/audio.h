#ifndef LDRUN_AUDIO_H
#define LDRUN_AUDIO_H

#include <stdint.h>
#include "m6803rt.h"
#include "ay8910.h"
#include "msm5205.h"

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

#define LDRUN_AUDIO_RATE       44100
#define LDRUN_AUDIO_MAX_BUF    4096
#define LDRUN_WAVEOUT_BUFS     8
#define LDRUN_WAVEOUT_SAMPLES  1024

typedef struct {
    uint8_t  a, b, cc;
    uint16_t x, s, pc;
    uint8_t  wai, nmi_line, nmi_pending, irq_line, cli_delay;
    uint64_t snd_cycles;
    uint8_t  ram[128];
    uint8_t  p1_ddr, p2_ddr, p1_data, p2_data, p2_written;
    uint8_t  port1, port2, sound_latch, msm_vck;
    double   vck_accum;
    AY8910   ay_45M;
    AY8910   ay_45L;
    MSM5205  msm1;
    MSM5205  msm2;
    uint64_t last_main_cycles;
    double   next_sample_cyc;
    float    hp_prev_x;
    float    hp_prev_y;
} LdrunAudioSave;

typedef struct {
    uint8_t  snd_rom[0x10000];
    M6803CPU snd_cpu;
    AY8910   ay_45M;
    AY8910   ay_45L;
    MSM5205  msm1;
    MSM5205  msm2;

    uint8_t  port1;
    uint8_t  port2;
    uint8_t  sound_latch;
    uint8_t  msm_vck;
    double   vck_accum;

    uint64_t last_main_cycles;
    double   next_sample_cyc;
    double   speed_ratio;
    double   drc_ratio;

    float    hp_prev_x;
    float    hp_prev_y;

    int16_t  pcm_buf[LDRUN_AUDIO_MAX_BUF * 2];
    int      pcm_count;

    int      enabled;
    int      muted;

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t snd_nmis;
    uint64_t snd_missing;
    uint64_t ay0_wr;
    uint64_t ay1_wr;
    uint64_t msm1_wr;
    uint64_t msm2_wr;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    HWAVEOUT hwo;
    WAVEHDR  whdr[LDRUN_WAVEOUT_BUFS];
    int16_t  wbuf[LDRUN_WAVEOUT_BUFS][LDRUN_WAVEOUT_SAMPLES * 2];
    int      wpos;
    int      waveout_open;
#endif
} LdrunAudio;

void ldrun_audio_bind(LdrunAudio *a);
int  ldrun_audio_load_roms(LdrunAudio *a, const char *rom_dir);
void ldrun_audio_reset(LdrunAudio *a);
void ldrun_audio_cmd_w(LdrunAudio *a, uint64_t main_cycles, uint8_t val);
void ldrun_audio_catchup_ctx(LdrunAudio *a, uint64_t main_cycles);
void ldrun_audio_save(const LdrunAudio *a, LdrunAudioSave *out);
void ldrun_audio_restore(LdrunAudio *a, const LdrunAudioSave *in);

int  ldrun_audio_open_waveout(LdrunAudio *a);
void ldrun_audio_close_waveout(LdrunAudio *a);
void ldrun_audio_clear_buffers_ctx(LdrunAudio *a);
void ldrun_audio_submit_ctx(LdrunAudio *a);

/* Driver-facing wrappers */
int  ldrun_audio_open(void);
void ldrun_audio_close(void);
void ldrun_audio_set_muted(int muted);
int  ldrun_audio_is_muted(void);
void ldrun_audio_clear_buffers(void);
void ldrun_audio_catchup(uint64_t main_cycles);
void ldrun_audio_submit(void);
void ldrun_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* LDRUN_AUDIO_H */

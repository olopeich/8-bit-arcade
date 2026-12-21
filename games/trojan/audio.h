#ifndef TROJAN_AUDIO_H
#define TROJAN_AUDIO_H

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
#include "msm5205.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TROJAN_AUDIO_RATE      44100
#define TROJAN_AUDIO_MAX_BUF   4096
#define TROJAN_WAVEOUT_BUFS    8
#define TROJAN_WAVEOUT_SAMPLES 1024

typedef struct {
    /* Sound Z80 #1 (tb_02.15h) architectural state */
    Z80Pair  snd_af, snd_bc, snd_de, snd_hl;
    Z80Pair  snd_af2, snd_bc2, snd_de2, snd_hl2;
    Z80Pair  snd_ix, snd_iy;
    uint16_t snd_sp, snd_pc;
    uint8_t  snd_i, snd_r, snd_iff1, snd_iff2, snd_im, snd_halted;
    uint8_t  snd_irq_pending, snd_ei_delay;
    uint64_t snd_cycles;

    /* 2 KB Sound RAM (0xC000..0xC7FF) */
    uint8_t  snd_ram[0x0800];

    /* Dual YM2203 OPN chips (1.5 MHz each) */
    Ym2203   ym[2];

    /* ADPCM Z80 #2 (tb_01.6d) architectural state (no RAM on hardware) */
    Z80Pair  adp_af, adp_bc, adp_de, adp_hl;
    Z80Pair  adp_af2, adp_bc2, adp_de2, adp_hl2;
    Z80Pair  adp_ix, adp_iy;
    uint16_t adp_sp, adp_pc;
    uint8_t  adp_i, adp_r, adp_iff1, adp_iff2, adp_im, adp_halted;
    uint8_t  adp_irq_pending, adp_ei_delay;
    uint64_t adp_cycles;

    /* OKI MSM5205 ADPCM decoder (384 kHz) */
    MSM5205  msm;

    /* Latches, reset, clocks & resampling state */
    uint8_t  sound_latch;
    uint8_t  sound_latch2;
    uint8_t  reset_asserted;
    uint8_t  pad0;
    uint64_t last_main_cycles;
    double   next_sample_cyc;
    double   next_vck_cyc;
    float    hp_prev_x;
    float    hp_prev_y;
} TrojanAudioSave;

typedef struct {
    uint8_t  snd_rom[0x8000];  /* tb_02.15h (32 KB) */
    uint8_t  adp_rom[0x4000];  /* tb_01.6d  (16 KB) */

    Z80CPU   snd_cpu;
    Z80CPU   adpcm_cpu;
    Ym2203   ym[2];
    MSM5205  msm;

    uint8_t  sound_latch;
    uint8_t  sound_latch2;
    uint8_t  reset_asserted;
    uint64_t last_main_cycles;
    double   next_sample_cyc;
    double   next_vck_cyc;
    float    hp_prev_x;
    float    hp_prev_y;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[TROJAN_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t snd_irqs;
    uint64_t snd_missing;
    uint64_t adpcm_irqs;
    uint64_t adpcm_missing;
    uint64_t msm_writes;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[TROJAN_WAVEOUT_BUFS];
    int16_t  wbuf[TROJAN_WAVEOUT_BUFS][TROJAN_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} TrojanAudio;

int  trojan_audio_load_roms(TrojanAudio *a, const char *rom_dir);
void trojan_audio_reset(TrojanAudio *a);
void trojan_audio_latch_w(TrojanAudio *a, uint64_t main_cycles, uint8_t val);
void trojan_audio_latch2_w(TrojanAudio *a, uint64_t main_cycles, uint8_t val);
void trojan_audio_reset_line(TrojanAudio *a, uint64_t main_cycles, int asserted);
void trojan_audio_trigger_sound_irq(TrojanAudio *a, uint64_t main_cycles);
void trojan_audio_catchup_ctx(TrojanAudio *a, uint64_t main_cycles);
void trojan_audio_save(const TrojanAudio *a, TrojanAudioSave *out);
void trojan_audio_restore(TrojanAudio *a, const TrojanAudioSave *in);

int  trojan_audio_open_waveout(TrojanAudio *a);
void trojan_audio_close_waveout(TrojanAudio *a);
void trojan_audio_clear_buffers_ctx(TrojanAudio *a);
void trojan_audio_submit_ctx(TrojanAudio *a);

/* Driver-level wrappers bound to the global TrojanAudio instance */
void trojan_audio_bind(TrojanAudio *a);
int  trojan_audio_open(void);
void trojan_audio_close(void);
void trojan_audio_set_muted(int muted);
int  trojan_audio_is_muted(void);
void trojan_audio_clear_buffers(void);
void trojan_audio_catchup(uint64_t cpu_cycles);
void trojan_audio_submit(void);
void trojan_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* TROJAN_AUDIO_H */

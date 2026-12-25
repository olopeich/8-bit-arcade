#ifndef SUPRMRIO_APU_H
#define SUPRMRIO_APU_H

#include <stdint.h>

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

#define SUPRMRIO_AUDIO_RATE      44100
#define SUPRMRIO_AUDIO_MAX_BUF   4096
#define SUPRMRIO_WAVEOUT_BUFS    8
#define SUPRMRIO_WAVEOUT_SAMPLES 1024

typedef struct {
    uint8_t  enabled;
    uint8_t  length_halt;
    uint8_t  const_vol;
    uint8_t  vol_period;
    uint8_t  duty;
    uint8_t  seq_pos;
    uint8_t  len_counter;
    uint8_t  env_start;
    uint8_t  env_div;
    uint8_t  env_decay;
    uint8_t  sweep_enable;
    uint8_t  sweep_period;
    uint8_t  sweep_negate;
    uint8_t  sweep_shift;
    uint8_t  sweep_reload;
    uint8_t  sweep_div;
    uint16_t timer_period;
    uint16_t timer_val;
} ApuPulse;

typedef struct {
    uint8_t  enabled;
    uint8_t  ctrl_halt;
    uint8_t  lin_reload_val;
    uint8_t  lin_reload_flag;
    uint8_t  lin_counter;
    uint8_t  len_counter;
    uint8_t  seq_pos;
    uint16_t timer_period;
    uint16_t timer_val;
} ApuTriangle;

typedef struct {
    uint8_t  enabled;
    uint8_t  length_halt;
    uint8_t  const_vol;
    uint8_t  vol_period;
    uint8_t  mode;
    uint8_t  len_counter;
    uint8_t  env_start;
    uint8_t  env_div;
    uint8_t  env_decay;
    uint16_t lfsr;
    uint16_t timer_period;
    uint16_t timer_val;
} ApuNoise;

typedef struct {
    uint8_t  enabled;
    uint8_t  loop;
    uint8_t  output_level;
    uint8_t  shift_reg;
    uint8_t  bits_remain;
    uint8_t  silence;
    uint8_t  sample_buf;
    uint8_t  buf_full;
    uint16_t sample_addr;
    uint16_t sample_len;
    uint16_t cur_addr;
    uint16_t bytes_remain;
    uint16_t timer_period;
    uint16_t timer_val;
} ApuDmc;

typedef struct {
    ApuPulse    pulse[2];
    ApuTriangle tri;
    ApuNoise    noise;
    ApuDmc      dmc;
    uint8_t     frame_mode;
    uint32_t    frame_cyc;
    uint8_t     odd_cycle;
    uint64_t    last_cpu_cycles;
    double      sample_accum;
    float       hp_prev_x;
    float       hp_prev_y;
} SuprmrioApuSave;

typedef struct SuprmrioApu {
    SuprmrioApuSave st;
    const uint8_t  *prg_rom; /* 32 KB @ $8000..$FFFF for DMC sample reads */

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[SUPRMRIO_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t reg_writes;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[SUPRMRIO_WAVEOUT_BUFS];
    int16_t  wbuf[SUPRMRIO_WAVEOUT_BUFS][SUPRMRIO_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} SuprmrioApu;

void    suprmrio_apu_reset(SuprmrioApu *a, const uint8_t *prg_rom);
uint8_t suprmrio_apu_read(SuprmrioApu *a, uint64_t cpu_cycles, uint16_t addr);
void    suprmrio_apu_write(SuprmrioApu *a, uint64_t cpu_cycles, uint16_t addr, uint8_t val);
void    suprmrio_apu_catchup_ctx(SuprmrioApu *a, uint64_t cpu_cycles);
void    suprmrio_apu_save(const SuprmrioApu *a, SuprmrioApuSave *out);
void    suprmrio_apu_restore(SuprmrioApu *a, const SuprmrioApuSave *in, const uint8_t *prg_rom);

int  suprmrio_apu_open_waveout(SuprmrioApu *a);
void suprmrio_apu_close_waveout(SuprmrioApu *a);
void suprmrio_apu_clear_buffers_ctx(SuprmrioApu *a);
void suprmrio_apu_submit_ctx(SuprmrioApu *a);

/* Driver-level global wrappers */
void suprmrio_apu_bind(SuprmrioApu *a);
int  suprmrio_apu_open(void);
void suprmrio_apu_close(void);
void suprmrio_apu_set_muted(int muted);
int  suprmrio_apu_is_muted(void);
void suprmrio_apu_clear_buffers(void);
void suprmrio_apu_catchup(uint64_t cpu_cycles);
void suprmrio_apu_submit(void);
void suprmrio_apu_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* SUPRMRIO_APU_H */

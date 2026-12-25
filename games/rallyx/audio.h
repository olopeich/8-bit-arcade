#ifndef RALLYX_AUDIO_H
#define RALLYX_AUDIO_H

#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include "namco_wsg.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RALLYX_AUDIO_RATE      44100
#define RALLYX_AUDIO_MAX_BUF   4096
#define RALLYX_WAVEOUT_BUFS    8
#define RALLYX_WAVEOUT_SAMPLES 1024

/* Clean-room discrete BANG explosion state (CD4006 LFSR + C35 RC + uA741 HP + C28 LP) */
typedef struct {
    uint32_t lfsr;
    double   clk_accum;
    uint8_t  bang_line;
    float    c35_v;
    float    bang_hp_x;
    float    bang_hp_y;
    float    bang_lp;
    uint64_t bang_triggers;
} RallyxBangState;

typedef struct {
    NamcoWsgState   wsg_state;
    RallyxBangState bang_state;
    uint64_t        last_z80_cycles;
    double          wsg_cyc_accum;
    double          out_accum;
    double          mix_sum;
    int             mix_count;
} RallyxAudioSave;

typedef struct RallyxAudio {
    NamcoWsg        wsg;
    RallyxBangState bang;

    uint64_t last_z80_cycles;
    double   wsg_cyc_accum;
    double   out_accum;
    double   mix_sum;
    int      mix_count;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[RALLYX_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[RALLYX_WAVEOUT_BUFS];
    int16_t  wbuf[RALLYX_WAVEOUT_BUFS][RALLYX_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} RallyxAudio;

int  rallyx_audio_load_roms(RallyxAudio *a, const char *rom_dir);
void rallyx_audio_reset(RallyxAudio *a, uint64_t z80_cycles);
void rallyx_audio_catchup_ctx(RallyxAudio *a, uint64_t z80_cycles);
void rallyx_audio_wsg_w(RallyxAudio *a, uint64_t z80_cycles, uint8_t offset, uint8_t data);
void rallyx_audio_bang_w(RallyxAudio *a, uint64_t z80_cycles, int state);
void rallyx_audio_save(const RallyxAudio *a, RallyxAudioSave *out);
void rallyx_audio_restore(RallyxAudio *a, const RallyxAudioSave *in);

int  rallyx_audio_open_waveout(RallyxAudio *a);
void rallyx_audio_close_waveout(RallyxAudio *a);
void rallyx_audio_clear_buffers_ctx(RallyxAudio *a);
void rallyx_audio_submit_ctx(RallyxAudio *a);

/* Driver-level wrappers bound to the global RallyxAudio instance */
void rallyx_audio_bind(RallyxAudio *a);
int  rallyx_audio_open(void);
void rallyx_audio_close(void);
void rallyx_audio_set_muted(int muted);
int  rallyx_audio_is_muted(void);
void rallyx_audio_clear_buffers(void);
void rallyx_audio_catchup(uint64_t cpu_cycles);
void rallyx_audio_submit(void);
void rallyx_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* RALLYX_AUDIO_H */

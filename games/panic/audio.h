#ifndef PANIC_AUDIO_H
#define PANIC_AUDIO_H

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

/* Clean-room Space Panic (Universal 1980) audio engine (BSD-3-Clause).
 * Combines cycle-accurate 1-bit DAC (0x700A bit 7) with procedural synthesis
 * for the 11 discrete analog sound triggers (0x7000..0x7009, 0x7800..0x7801,
 * plus coin insert). Reference: MAME src/mame/universal/cosmic.cpp.
 */

#define PANIC_AUDIO_RATE      44100
#define PANIC_AUDIO_MAX_BUF   4096
#define PANIC_WAVEOUT_BUFS    8
#define PANIC_WAVEOUT_SAMPLES 1024

typedef enum {
    PANIC_SND_NONE = 0,
    PANIC_SND_WALK,
    PANIC_SND_STAIRS,
    PANIC_SND_HANG,
    PANIC_SND_FALLING,
    PANIC_SND_ESCAPING,
    PANIC_SND_ENEMY_DIE,
    PANIC_SND_PLAYER_DIE,
    PANIC_SND_ENEMY_LAUGH,
    PANIC_SND_EXTEND,
    PANIC_SND_OXYGEN,
    PANIC_SND_COIN
} PanicSndKind;

typedef struct {
    uint8_t  kind;       /* PanicSndKind */
    uint8_t  loop;
    uint32_t pos;        /* samples elapsed since trigger */
    uint32_t len;        /* total samples (or loop period) */
    double   phase;
    double   phase2;
} PanicVoice;

typedef struct {
    uint8_t    sound_enabled;
    uint8_t    dac_level;
    uint32_t   lfsr;
    PanicVoice ch[7];    /* Channels 0..6 mirroring MAME sample gating */
    float      hp_prev_x;
    float      hp_prev_y;
    uint64_t   last_main_cyc;
    double     sample_accum;
} PanicAudioSave;

typedef struct PanicAudio {
    PanicAudioSave st;

    int      enabled;
    int      muted;
    double   speed_ratio;
    int      pcm_count;
    int16_t  pcm_buf[PANIC_AUDIO_MAX_BUF * 2];
    double   drc_ratio;

    /* Diagnostics */
    uint64_t reg_writes;
    uint64_t dac_writes;
    uint64_t samples_generated;
    int16_t  peak_sample;

#ifdef _WIN32
    int      waveout_open;
    HWAVEOUT hwo;
    WAVEHDR  whdr[PANIC_WAVEOUT_BUFS];
    int16_t  wbuf[PANIC_WAVEOUT_BUFS][PANIC_WAVEOUT_SAMPLES * 2];
    int      wpos;
#endif
} PanicAudio;

void panic_audio_bind(PanicAudio *a);
void panic_audio_reset(PanicAudio *a);
void panic_audio_write(PanicAudio *a, uint64_t main_cyc, uint8_t offset, uint8_t val);
void panic_audio_write2(PanicAudio *a, uint64_t main_cyc, uint8_t offset, uint8_t val);
void panic_audio_trigger_coin(PanicAudio *a, uint64_t main_cyc);
void panic_audio_catchup_ctx(PanicAudio *a, uint64_t main_cyc);
void panic_audio_save(const PanicAudio *a, PanicAudioSave *out);
void panic_audio_restore(PanicAudio *a, const PanicAudioSave *in);

int  panic_audio_open_waveout(PanicAudio *a);
void panic_audio_close_waveout(PanicAudio *a);
void panic_audio_clear_buffers_ctx(PanicAudio *a);
void panic_audio_submit_ctx(PanicAudio *a);

/* Driver-level wrappers */
int  panic_audio_open(void);
void panic_audio_close(void);
void panic_audio_set_muted(int muted);
int  panic_audio_is_muted(void);
void panic_audio_clear_buffers(void);
void panic_audio_catchup(uint64_t cpu_cycles);
void panic_audio_submit(void);
void panic_audio_set_speed(double ratio);

#ifdef __cplusplus
}
#endif

#endif /* PANIC_AUDIO_H */

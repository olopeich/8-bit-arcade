#ifndef DDRAGON2_OKIM6295_H
#define DDRAGON2_OKIM6295_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Pure-POD clean-room OKI MSM6295 4-channel ADPCM voice synthesizer
 * modeled after MAME src/devices/sound/okim6295.cpp (BSD-3-Clause).
 */

#define OKIM6295_VOICES   4
#define OKIM6295_ROM_SIZE 0x40000u

typedef struct {
    uint32_t base_offset;
    uint32_t sample;
    uint32_t count;
    int32_t  signal;       /* 12-bit signed (-2048..2047) */
    int32_t  step;         /* step index (0..48) */
    uint8_t  playing;
    uint8_t  volume_idx;   /* 0..15 (0..8 active, 9..15 silent) */
    uint8_t  pad0[2];
} OkiM6295Voice;

typedef struct {
    OkiM6295Voice voice[OKIM6295_VOICES];
    int16_t  command;      /* -1 when idle, 0..127 waiting for second byte */
    uint8_t  pin7;         /* 1 => /132 (8 kHz @ 1.056 MHz), 0 => /165 */
    uint8_t  pad0;
    double   sample_accum;
    float    last_out;

    /* Diagnostics */
    uint64_t starts;
    uint64_t stops;
    uint64_t samples_stepped;
} OkiM6295;

void    okim6295_init_tables(void);
void    okim6295_reset(OkiM6295 *o, uint8_t pin7);
uint8_t okim6295_read(const OkiM6295 *o);
void    okim6295_write(OkiM6295 *o, uint8_t data, const uint8_t *rom, uint32_t rom_size);
float   okim6295_render_sample(OkiM6295 *o, const uint8_t *rom, uint32_t rom_size,
                               double clock_hz, double out_rate);

#ifdef __cplusplus
}
#endif

#endif /* DDRAGON2_OKIM6295_H */

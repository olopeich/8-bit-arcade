#ifndef CRIMFGHT_K007232_H
#define CRIMFGHT_K007232_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Konami K007232 dual-channel 7-bit PCM sample controller
 * modeled after MAME src/devices/sound/k007232.cpp (BSD-3-Clause).
 */
typedef struct {
    uint8_t  vol[2];
    uint32_t addr;
    int32_t  counter;
    uint32_t start;
    uint16_t step;
    uint32_t bank;
    uint8_t  play;
    uint8_t  pad;
} K007232Chan;

typedef struct {
    K007232Chan ch[2];
    uint8_t     wreg[16];
    double      accum;
    int32_t     last_a;
    int32_t     last_b;
    uint64_t    reg_writes;
    uint64_t    key_ons;
} K007232;

void    k007232_reset(K007232 *k);
uint8_t k007232_read(K007232 *k, uint8_t offset, const uint8_t *rom, uint32_t rom_size);
void    k007232_write(K007232 *k, uint8_t offset, uint8_t data, const uint8_t *rom, uint32_t rom_size);
void    k007232_set_bank(K007232 *k, int chan_a_bank, int chan_b_bank);
void    k007232_set_volume(K007232 *k, int ch, uint8_t vol_a, uint8_t vol_b);
void    k007232_render_stereo(K007232 *k, const uint8_t *rom, uint32_t rom_size,
                              double clock_hz, double out_rate,
                              float *out_l, float *out_r);

#ifdef __cplusplus
}
#endif

#endif /* CRIMFGHT_K007232_H */

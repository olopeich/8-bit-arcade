#ifndef RENEGADE_MSM5205_H
#define RENEGADE_MSM5205_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int32_t signal;    /* 12-bit signed (-2048..2047) */
    int32_t step;      /* step index (0..48) */
    uint8_t data;      /* 4-bit ADPCM nibble latch */
    uint8_t reset;     /* 1 = reset held */
    uint8_t s1;        /* prescaler select bit 0 */
    uint8_t s2;        /* prescaler select bit 1 */
    uint8_t bitwidth;  /* 3 or 4 */
} MSM5205;

void    msm5205_init_tables(void);
void    msm5205_reset(MSM5205 *m);
void    msm5205_playmode_w(MSM5205 *m, uint8_t mode);
void    msm5205_reset_w(MSM5205 *m, uint8_t state);
void    msm5205_data_w(MSM5205 *m, uint8_t data);
int     msm5205_prescaler(const MSM5205 *m);
void    msm5205_step_adpcm(MSM5205 *m);
float   msm5205_output(const MSM5205 *m);

#ifdef __cplusplus
}
#endif

#endif /* RENEGADE_MSM5205_H */

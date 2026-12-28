#ifndef PACMAN_NAMCO_WSG_H
#define PACMAN_NAMCO_WSG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t frequency;
    uint32_t counter;
    uint8_t  volume;
    uint8_t  waveform;
} NamcoVoice;

/* POD-serializable state of 3-voice Namco WSG (Pac-Man) */
typedef struct {
    uint8_t    regs[0x20];
    NamcoVoice v[3];
    uint8_t    sound_enable;
    uint64_t   reg_writes;
} NamcoWsgState;

typedef struct {
    uint8_t       wave_prom[256]; /* 82s126.1m: 8 waveforms x 32 4-bit samples */
    NamcoWsgState st;
} NamcoWsg;

void namco_wsg_reset(NamcoWsg *w);
void namco_wsg_set_enable(NamcoWsg *w, int enable);
void namco_wsg_write(NamcoWsg *w, uint8_t offset, uint8_t data);
int  namco_wsg_tick_96k(NamcoWsg *w);

#ifdef __cplusplus
}
#endif

#endif /* PACMAN_NAMCO_WSG_H */

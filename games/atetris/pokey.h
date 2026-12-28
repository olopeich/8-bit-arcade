#ifndef ATETRIS_POKEY_H
#define ATETRIS_POKEY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Atari C012294 / 137430-001 POKEY sound + I/O + LFSR emulator.
 * Self-contained POD struct suitable for save-states and reuse across Atari titles.
 */
typedef struct {
    uint8_t audf;
    uint8_t audc;
    uint8_t output;
    uint8_t filter_sample;
    int32_t counter;
    int32_t borrow_cnt;
} PokeyChannel;

typedef struct {
    PokeyChannel ch[4];
    uint8_t      audctl;
    uint8_t      skctl;
    uint8_t      allpot_in;
    uint8_t      allpot_latched;
    uint8_t      irqen;
    uint8_t      irqst;
    uint8_t      skstat;
    uint8_t      pad;
    uint32_t     out_raw;
    int32_t      out_linear;
    uint32_t     p4;
    uint32_t     p5;
    uint32_t     p9;
    uint32_t     p17;
    int32_t      clk28;
    int32_t      clk114;
    uint64_t     reg_writes;
} Pokey;

void    pokey_reset(Pokey *p);
uint8_t pokey_read(Pokey *p, uint8_t reg);
void    pokey_write(Pokey *p, uint8_t reg, uint8_t val);
void    pokey_step_clocks(Pokey *p, uint32_t clocks);
int32_t pokey_sample_linear(const Pokey *p);
int64_t pokey_step_and_accum(Pokey *p, uint32_t clocks);

#ifdef __cplusplus
}
#endif

#endif /* ATETRIS_POKEY_H */

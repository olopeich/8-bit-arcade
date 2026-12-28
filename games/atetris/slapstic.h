#ifndef ATETRIS_SLAPSTIC_H
#define ATETRIS_SLAPSTIC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Atari Slapstic 137412-101 state machine (Tetris / ESB).
 * Monitors accesses in 0x6000..0x7FFF (13 address lines, range_mask = 0xE000).
 * Starting bank is 3; Atari Tetris wires banks (0,2)->0 and (1,3)->1.
 */
enum {
    SLAP_IDLE = 0,
    SLAP_ACTIVE,
    SLAP_ALT_VALID,
    SLAP_ALT_SELECT,
    SLAP_ALT_COMMIT,
    SLAP_BIT_LOAD,
    SLAP_BIT_SET_ODD,
    SLAP_BIT_SET_EVEN
};

typedef struct {
    uint8_t  state;
    uint8_t  current_bank; /* 0..3 (starts at 3) */
    uint8_t  loaded_bank;  /* 0..3 */
    uint8_t  pad;
    uint64_t switches;     /* diagnostic bank-change count */
} Slapstic101;

void    slapstic101_reset(Slapstic101 *s);
void    slapstic101_access(Slapstic101 *s, uint16_t addr);
uint8_t slapstic101_bank(const Slapstic101 *s);

#ifdef __cplusplus
}
#endif

#endif /* ATETRIS_SLAPSTIC_H */

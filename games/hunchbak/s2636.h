#ifndef HUNCHBAK_S2636_H
#define HUNCHBAK_S2636_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Clean-room Signetics 2636 Programmable Video Interface (BSD-3-Clause).
 * Reference specification: MAME src/devices/machine/s2636.cpp.
 */

#define S2636_IS_PIXEL_DRAWN(p) (((p) & 0x08u) != 0u)
#define S2636_PIXEL_COLOR(p)    ((p) & 0x07u)

typedef struct {
    uint8_t regs[256];
    int     x_offset;
    int     y_offset;
} S2636;

void    s2636_init(S2636 *s, int x_offset, int y_offset);
void    s2636_reset(S2636 *s);
uint8_t s2636_read(S2636 *s, uint8_t offset);
void    s2636_write(S2636 *s, uint8_t offset, uint8_t data);

/* Render visible area x=[0..239], y=[8..255] into bitmap[256][256].
 * Non-zero pixels have bit 3 set (0x08 | color3).
 */
void    s2636_update(S2636 *s, uint8_t bitmap[256][256]);

#ifdef __cplusplus
}
#endif

#endif /* HUNCHBAK_S2636_H */

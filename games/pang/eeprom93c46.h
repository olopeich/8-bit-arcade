#ifndef PANG_EEPROM93C46_H
#define PANG_EEPROM93C46_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Pure-POD clean-room 93C46 16-bit x 64-word (128-byte) Microwire serial EEPROM. */

#define EEPROM93C46_WORDS 64

typedef struct {
    uint16_t data[EEPROM93C46_WORDS];
    uint8_t  cs;
    uint8_t  clk;
    uint8_t  di;
    uint8_t  do_line;
    uint8_t  ewen;
    uint8_t  state;        /* 0=WAIT_START, 1=RECV_CMD, 2=SEND_DATA, 3=RECV_DATA, 4=RECV_WRAL, 5=DONE */
    uint8_t  bits_left;
    uint8_t  cur_addr;
    uint16_t shift_reg;
    uint16_t pad0;
} Eeprom93C46;

void    eeprom93c46_init(Eeprom93C46 *e);
void    eeprom93c46_cs_w(Eeprom93C46 *e, uint8_t state);
void    eeprom93c46_clk_w(Eeprom93C46 *e, uint8_t state);
void    eeprom93c46_di_w(Eeprom93C46 *e, uint8_t state);
uint8_t eeprom93c46_do_r(const Eeprom93C46 *e);

#ifdef __cplusplus
}
#endif

#endif /* PANG_EEPROM93C46_H */

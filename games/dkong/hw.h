#ifndef DKONG_HW_H
#define DKONG_HW_H

#include <stdint.h>
#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t address;
    uint16_t count;   /* 14-bit counter: transfers (count + 1) bytes */
    uint8_t  mode;    /* 0=verify, 1=write, 2=read (after reverse_rw) */
} DkongDMAChannel;

typedef struct {
    DkongDMAChannel ch[4];
    uint8_t  msb;           /* shared flip-flop: 0=LSB, 1=MSB */
    uint8_t  transfer_mode; /* bits 0..3 enable, 4 rot prio, 6 TC stop, 7 autoload */
    uint8_t  status;        /* bits 0..3 TC flags (cleared on read) */
    uint8_t  request;       /* DREQ lines (bits 0..3) */
    int      last_channel;  /* for rotating priority */
    uint8_t  dma_latch;     /* 1-byte latch connecting ch0 (read) -> ch1 (write) */

    /* Diagnostics */
    uint64_t transfers;
    uint64_t bytes_copied;
} DkongDMA8257;

struct DkongAudio;

typedef struct {
    DkongDMA8257 dma;

    /* Video / system latches */
    uint8_t flipscreen;     /* 0x7D82 bit 0 */
    uint8_t sprite_bank;    /* 0x7D83 bit 0 */
    uint8_t nmi_mask;       /* 0x7D84 bit 0 */
    uint8_t palette_bank;   /* 0x7D86 (bit 0), 0x7D87 (bit 1) */
    uint8_t grid_enable;    /* 0x7D81 bit 0 (radarscp) */
    uint8_t grid_color;     /* 0x7C80 bits 0..2 (radarscp) */

    /* Audio latches (also mirrored to audio->mcu when attached) */
    uint8_t sound_latch;    /* 0x7C00 write */
    uint8_t sound_bits;     /* 0x7D00..0x7D07 bit writes */
    uint8_t sound_irq;      /* 0x7D80 write */

    /* Optional Intel 8035 audio subsystem */
    struct DkongAudio *audio;

    /* Input ports (active-high in dkong) */
    uint8_t in0;            /* 0x7C00 read: P1 controls */
    uint8_t in1;            /* 0x7C80 read: P2 controls */
    uint8_t in2;            /* 0x7D00 read: bit 0=service/diag, 2=Start1, 3=Start2, 6=snd, 7=Coin1 */
    uint8_t dsw0;           /* 0x7D80 read: default 0x80 (3 lives, 7000, 1C_1C, Upright) */

    /* Diagnostics */
    uint64_t mmio_reads;
    uint64_t mmio_writes;
} DkongHW;

void    dkong_hw_init(DkongHW *hw);
void    dkong_hw_attach(Z80CPU *cpu, DkongHW *hw);
uint8_t dkong_hw_read(Z80CPU *c, uint16_t addr);
void    dkong_hw_write(Z80CPU *c, uint16_t addr, uint8_t val);
void    dkong_dma_run(Z80CPU *c, DkongHW *hw);

#ifdef __cplusplus
}
#endif

#endif /* DKONG_HW_H */

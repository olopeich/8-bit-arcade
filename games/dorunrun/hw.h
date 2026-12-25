#ifndef DORUNRUN_HW_H
#define DORUNRUN_HW_H

#include <stdint.h>
#include "cpurt.h"

#ifdef __cplusplus
extern "C" {
#endif

struct DorunrunAudio;

typedef struct {
    /* Recompiled sub Z80 CPU (sound + TMS1025 input mux + NMI latch) */
    Z80CPU   sub_cpu;

    /* 9-byte dual-port communication buffers (MAME docastle.cpp buffer0/buffer1) */
    uint8_t  buffer0[9];     /* main -> sub (0xA000..0xA008 -> 0xE000..0xE008) */
    uint8_t  buffer1[9];     /* sub -> main (0xE000..0xE008 -> 0xA000..0xA008) */
    uint8_t  sub_wait_reply; /* 1 while running sub NMI until buffer1[8] is written */

    /* TMS1025 delayed-read input mux + flipscreen latch */
    uint8_t  tms_sel;
    uint8_t  tms_h;
    uint8_t  flip_screen;

    /* CRTC HD6845S register shadow */
    uint8_t  crtc_addr;
    uint8_t  crtc_regs[18];

    /* Active-LOW inputs & DIP switches (read by sub CPU via TMS1025) */
    uint8_t  joys;
    uint8_t  buttons;
    uint8_t  system;
    uint8_t  dsw1;
    uint8_t  dsw2;

    /* Diagnostics */
    uint64_t mmio_reads;
    uint64_t mmio_writes;
    uint64_t sub_nmi_count;
    uint64_t sub_irq_count;
    uint64_t handshake_w;
    uint64_t handshake_r;
    uint64_t tms_reads;

    /* Runtime audio pointer (saved/restored as NULL and re-attached) */
    struct DorunrunAudio *audio;
} DorunrunHW;

void dorunrun_hw_init(DorunrunHW *hw, const uint8_t *sub_rom, const char *missing_path);
void dorunrun_hw_attach(Z80CPU *main_cpu, DorunrunHW *hw);
void dorunrun_hw_run_frame(Z80CPU *main_cpu, DorunrunHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* DORUNRUN_HW_H */

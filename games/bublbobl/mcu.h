#ifndef BUBLBOBL_MCU_H
#define BUBLBOBL_MCU_H

#include "m6803rt.h"
#include <stdint.h>

typedef void (*BublboblMainIrqFn)(void *user);
typedef uint8_t (*BublboblMuxReadFn)(void *user, int port_idx);

/* Motorola MC6801U4 MCU state for Bubble Bobble (a78-01.17 @ 0xF000..0xFFFF) */
typedef struct {
    M6803CPU cpu;
    uint8_t  rom64k[0x10000];
    uint8_t  ram[192];       /* Internal MC6801U4 RAM: 0x0040..0x00FF */

    uint8_t  ddr1, ddr2, ddr3, ddr4;
    uint8_t  p1_data, p2_data, p3_data, p4_data;
    uint8_t  p1_out, p2_out, p3_out, p4_out;
    uint8_t  port3_in;
    uint8_t  p3csr;          /* 0x0F: bit 7 = IS3 latch flag */
    uint8_t  u4_regs[0x20];  /* Extra MC6801U4 registers (0x08..0x1F) */

    uint8_t  in0;
    uint8_t  reset_asserted;
    uint64_t irq_triggers;
    uint64_t shram_reads;
    uint64_t shram_writes;
    uint64_t mcu_missing;

    /* External host hooks (re-attached after savestate restore) */
    uint8_t          *mcu_sharedram;
    BublboblMainIrqFn trigger_main_irq;
    BublboblMuxReadFn read_mux_port;
    void             *host_user;
} BublboblMCU;

/* Pure-POD savestate snapshot for MCU */
typedef struct {
    uint8_t  a, b, cc;
    uint8_t  wai, slp, nmi_line, nmi_pending, irq_line;
    uint8_t  cli_delay, stop, tcsr, pending_tcsr, latch09, pad0;
    uint16_t x, s, pc, timer_cnt, timer_ocr;
    uint64_t timer_last_cyc, cycles;

    uint8_t  ram[192];
    uint8_t  ddr1, ddr2, ddr3, ddr4;
    uint8_t  p1_data, p2_data, p3_data, p4_data;
    uint8_t  p1_out, p2_out, p3_out, p4_out;
    uint8_t  port3_in, p3csr, reset_asserted, pad1;
    uint8_t  u4_regs[0x20];
} BublboblMCUSave;

int  bublbobl_mcu_load_rom(BublboblMCU *m, const char *rom_dir);
void bublbobl_mcu_attach(BublboblMCU *m, uint8_t *mcu_sharedram,
                         BublboblMainIrqFn irq_cb, BublboblMuxReadFn mux_cb, void *host_user);
void bublbobl_mcu_reset(BublboblMCU *m);
void bublbobl_mcu_set_reset_line(BublboblMCU *m, int asserted);
void bublbobl_mcu_run_to(BublboblMCU *m, uint64_t target_cyc);
void bublbobl_mcu_save(const BublboblMCU *m, BublboblMCUSave *out);
void bublbobl_mcu_restore(BublboblMCU *m, const BublboblMCUSave *in);

#endif /* BUBLBOBL_MCU_H */

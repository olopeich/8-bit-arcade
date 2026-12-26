#ifndef COMMON_M6803RT_H
#define COMMON_M6803RT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct M6803CPU M6803CPU;

typedef uint8_t (*M6803PortReadFn)(void *user);
typedef void    (*M6803PortWriteFn)(void *user, uint8_t val);
typedef uint8_t (*M6803MemReadFn)(void *user, uint16_t addr);
typedef void    (*M6803MemWriteFn)(void *user, uint16_t addr, uint8_t val);

/* Motorola M6803 / M6801 CPU state */
struct M6803CPU {
    uint8_t  a;
    uint8_t  b;
    uint8_t  cc;          /* 11HINZVC (bits 7..6 always 1) */
    uint16_t x;
    uint16_t s;
    uint16_t pc;

    uint8_t  wai;
    uint8_t  slp;
    uint8_t  nmi_line;
    uint8_t  nmi_pending;
    uint8_t  irq_line;
    uint8_t  cli_delay;
    uint8_t  stop;

    /* HD63701 / M6801 internal 16-bit free-running timer (enabled when timer_enabled != 0) */
    uint8_t  timer_enabled;
    uint8_t  tcsr;
    uint8_t  pending_tcsr;
    uint8_t  latch09;
    uint16_t timer_cnt;
    uint16_t timer_ocr;
    uint64_t timer_last_cyc;

    uint8_t  missing_hit;
    uint16_t missing_pc;
    uint16_t missing_from;

    uint64_t cycles;

    /* Internal M6803 RAM (0x0080..0x00FF) and Port 1 / Port 2 registers */
    uint8_t  ram[128];
    uint8_t  p1_ddr;
    uint8_t  p2_ddr;
    uint8_t  p1_data;
    uint8_t  p2_data;
    uint8_t  p2_written;
    uint8_t  ext_io_mode; /* 0 = standard M6803 I/O + 128B RAM; 1 = delegate all R/W to ext_read/ext_write */

    /* Backing ROM pointer (64 KB flat image) */
    const uint8_t *rom;

    /* External callbacks (re-attached after savestate restore) */
    M6803PortReadFn  p1_in;
    M6803PortWriteFn p1_out;
    M6803PortReadFn  p2_in;
    M6803PortWriteFn p2_out;
    M6803MemReadFn   ext_read;
    M6803MemWriteFn  ext_write;
    void            *user;
};

#define M6803_CC_C 0x01u
#define M6803_CC_V 0x02u
#define M6803_CC_Z 0x04u
#define M6803_CC_N 0x08u
#define M6803_CC_I 0x10u
#define M6803_CC_H 0x20u

#define M6803_TCSR_ETOI 0x04u
#define M6803_TCSR_EOCI 0x08u
#define M6803_TCSR_EICI 0x10u
#define M6803_TCSR_TOF  0x20u
#define M6803_TCSR_OCF  0x40u
#define M6803_TCSR_ICF  0x80u

void     m6803_timer_sync(M6803CPU *c);
uint64_t m6803_next_timer_cycle(const M6803CPU *c);

void     m6803_reset(M6803CPU *c);
uint8_t  m6803_r8(M6803CPU *c, uint16_t addr);
void     m6803_w8(M6803CPU *c, uint16_t addr, uint8_t val);
uint16_t m6803_r16(M6803CPU *c, uint16_t addr);
void     m6803_w16(M6803CPU *c, uint16_t addr, uint16_t val);

void     m6803_push8(M6803CPU *c, uint8_t val);
uint8_t  m6803_pull8(M6803CPU *c);
void     m6803_push16(M6803CPU *c, uint16_t val);
uint16_t m6803_pull16(M6803CPU *c);

void     m6803_set_nmi(M6803CPU *c, int state);
void     m6803_set_irq(M6803CPU *c, int state);
void     m6803_enter_irq(M6803CPU *c, uint16_t vector);
int      m6803_check_irq(M6803CPU *c);
void     m6803_rti(M6803CPU *c);
void     m6803_swi(M6803CPU *c);
void     m6803_missing(M6803CPU *c, uint16_t pc, uint16_t from_pc);

/* ALU & flag helpers */
uint8_t  m6803_add8(M6803CPU *c, uint8_t a, uint8_t b, uint8_t cin);
uint8_t  m6803_sub8(M6803CPU *c, uint8_t a, uint8_t b, uint8_t cin);
uint16_t m6803_add16(M6803CPU *c, uint16_t a, uint16_t b);
uint16_t m6803_sub16(M6803CPU *c, uint16_t a, uint16_t b);
uint8_t  m6803_neg8(M6803CPU *c, uint8_t a);
uint8_t  m6803_com8(M6803CPU *c, uint8_t a);
uint8_t  m6803_lsr8(M6803CPU *c, uint8_t a);
uint8_t  m6803_ror8(M6803CPU *c, uint8_t a);
uint8_t  m6803_asr8(M6803CPU *c, uint8_t a);
uint8_t  m6803_asl8(M6803CPU *c, uint8_t a);
uint8_t  m6803_rol8(M6803CPU *c, uint8_t a);
uint8_t  m6803_inc8(M6803CPU *c, uint8_t a);
uint8_t  m6803_dec8(M6803CPU *c, uint8_t a);
void     m6803_tst8(M6803CPU *c, uint8_t a);
uint8_t  m6803_clr8(M6803CPU *c);
uint8_t  m6803_nzv0_8(M6803CPU *c, uint8_t a);
uint16_t m6803_nzv0_16(M6803CPU *c, uint16_t a);
void     m6803_lsrd(M6803CPU *c);
void     m6803_asld(M6803CPU *c);
void     m6803_daa(M6803CPU *c);
void     m6803_mul(M6803CPU *c);

static inline uint16_t m6803_get_d(const M6803CPU *c) {
    return (uint16_t)(((uint16_t)c->a << 8) | c->b);
}

static inline void m6803_set_d(M6803CPU *c, uint16_t d) {
    c->a = (uint8_t)(d >> 8);
    c->b = (uint8_t)(d & 0xFFu);
}

#ifdef __cplusplus
}
#endif

#endif /* COMMON_M6803RT_H */

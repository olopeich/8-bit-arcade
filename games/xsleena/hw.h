#ifndef XSLEENA_HW_H
#define XSLEENA_HW_H

#include <stdint.h>
#include "m6809rt.h"
#include "taito68705.h"
#include "config.h"

#ifdef __cplusplus
extern "C" {
#endif

struct XsleenaVideo;
struct XsleenaAudio;

typedef struct {
    uint8_t  palette_base[512]; /* 0x3C00..0x3DFF: G<<4 | R */
    uint8_t  palette_ext[512];  /* 0x3E00..0x3FFF: xxxx | B */
    uint8_t  scrollx[2][2];     /* [0] @ 0x3A04..0x3A05, [1] @ 0x3A00..0x3A01 */
    uint8_t  scrolly[2][2];     /* [0] @ 0x3A06..0x3A07, [1] @ 0x3A02..0x3A03 */
    uint8_t  pri;               /* 0x3A0F bits 0..2 */
    uint8_t  flip_screen;       /* 0x3A0D bit 0 */
    uint8_t  vblank;            /* VBLANK status (vcount >= 247) */
    uint8_t  soundlatch;        /* 0x3A08 */
    uint32_t nmi_count;
    uint32_t firq_count;
    uint32_t irq_a_count;
    uint32_t irq_b_count;
    uint32_t mcu_cmd_count;
    uint32_t sound_cmd_count;
} XsleenaHWSave;

/* Flat POD snapshot of Taito68705 + M68705 state (no callbacks or ROM). */
typedef struct {
    uint16_t pc;
    uint8_t  sp, a, x, cc;
    uint8_t  irq_line, timer_irq_line, pending_interrupts, in_reset;
    uint8_t  port_input[3];
    uint8_t  port_latch[3];
    uint8_t  port_ddr[3];
    uint8_t  tdr, tcr, prescale;
    uint8_t  timer_mor_mode, timer_divisor, timer_source, timer_pin;
    uint32_t timer_edges;
    uint8_t  pcr;
    uint8_t  ram[112];
    uint64_t cycles;

    uint8_t  latch_driven, reset_input, host_flag, mcu_flag;
    uint8_t  host_latch, mcu_latch, pa_output, pb_output;
} XsleenaMcuSave;

typedef struct {
    XsleenaHWSave state;
    Taito68705    mcu;

    uint8_t p1_in;
    uint8_t p2_in;
    uint8_t dsw0;
    uint8_t dsw1;
    uint8_t overclock; /* 1..4 (CPU A & B cycle multiplier; audio stays at 1x) */

    M6809CPU *cpu_a;
    M6809CPU *cpu_b;
    const uint8_t (*rom_a_banks)[0x4000];
    const uint8_t (*rom_b_banks)[0x4000];

    struct XsleenaVideo *video;
    struct XsleenaAudio *audio;
} XsleenaHW;

void xsleena_hw_reset(XsleenaHW *hw, M6809CPU *cpu_a, M6809CPU *cpu_b,
                      const uint8_t rom_a_banks[2][0x4000],
                      const uint8_t rom_b_banks[2][0x4000],
                      const uint8_t mcu_rom[0x0800]);
void xsleena_hw_attach_a(M6809CPU *cpu_a, XsleenaHW *hw);
void xsleena_hw_attach_b(M6809CPU *cpu_b, XsleenaHW *hw);

void xsleena_hw_save_mcu(const Taito68705 *src, XsleenaMcuSave *dst);
void xsleena_hw_load_mcu(Taito68705 *dst, const XsleenaMcuSave *src);

/* Internal dual-CPU hooks shared between game_xsleena.c and cpu_host_xsleena.c */
void xsleena_reset_dual(M6809CPU *cpu_a, M6809CPU *cpu_b,
                        const DkongConfig *cfg, const char *missing_path);
void xsleena_on_scanline_start(M6809CPU *cpu_a, int scanline);
void xsleena_step_mcu(uint64_t cpu_a_cycles);
void xsleena_render_full_snapshot(const M6809CPU *cpu_a);
void xsleena_sync_banks_after_load(M6809CPU *cpu_a, M6809CPU *cpu_b);
int  xsleena_get_overclock(void);
void xsleena_set_overclock(uint8_t oc);

#ifdef __cplusplus
}
#endif

#endif /* XSLEENA_HW_H */

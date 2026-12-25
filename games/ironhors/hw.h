#ifndef IRONHORS_HW_H
#define IRONHORS_HW_H

#include <stdint.h>
#include "m6809rt.h"

#ifdef __cplusplus
extern "C" {
#endif

struct IronhorsAudio;

typedef struct {
    uint8_t  charbank;
    uint8_t  spriterambank;
    uint8_t  palettebank;
    uint8_t  flip_screen;
    uint32_t frame_num;
    uint64_t firq_count;
    uint64_t nmi_count;
    uint64_t sound_cmd_count;
    uint64_t sound_irq_count;
} IronhorsHWState;

typedef struct {
    IronhorsHWState       state;
    uint8_t               system_in;
    uint8_t               p1_in;
    uint8_t               p2_in;
    uint8_t               dsw1;
    uint8_t               dsw2;
    uint8_t               dsw3;
    struct IronhorsAudio *audio;
} IronhorsHW;

void    ironhors_hw_reset(IronhorsHW *hw);
void    ironhors_hw_attach(M6809CPU *cpu, IronhorsHW *hw);
uint8_t ironhors_hw_read(M6809CPU *cpu, uint16_t addr);
void    ironhors_hw_write(M6809CPU *cpu, uint16_t addr, uint8_t val);
void    ironhors_hw_run_frame(M6809CPU *cpu, IronhorsHW *hw, uint64_t target_cycles);

#ifdef __cplusplus
}
#endif

#endif /* IRONHORS_HW_H */

#ifndef SPLATTER_HW_H
#define SPLATTER_HW_H

#include <stdint.h>

#include "audio.h"
#include "game_api.h"
#include "m6803rt.h"
#include "m6809rt.h"
#include "video.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SPLATTER_MAINROM_SIZE  0x80000u /* 512 KB (8 x 64 KB) */
#define SPLATTER_AUDIOROM_SIZE 0x20000u /* 128 KB (2 x 64 KB) */
#define SPLATTER_MCUROM_SIZE   0x01000u /* 4 KB internal HD63701V0 ROM */
#define SPLATTER_VOICEROM_SIZE 0x80000u /* 512 KB (4 x 128 KB) */

typedef struct {
    uint32_t c117_offsets[2][8];
    uint8_t  subres;
    uint8_t  shared_ram[0x8000];
    uint8_t  scratchpad[0x0800];
    uint8_t  triram[0x0800];
    uint8_t  sound_ram[0x2000];
    uint8_t  nvram[0x0800];
    uint8_t  sound_bank;
    uint8_t  mcu_bank;
    uint8_t  mcu_patch_data;
    uint8_t  key_regs[8];
    uint32_t rng_state;
    uint8_t  dipsw;
    uint8_t  control0;
    uint8_t  control1;
    uint8_t  coin_in;
} SplatterHWState;

typedef struct {
    const uint8_t *mainrom;
    const uint8_t *audiocpu_rom;
    const uint8_t *mcu_rom;
    const uint8_t *voice_rom;

    SplatterVideo *video;
    SplatterAudio *audio;

    M6809CPU *maincpu;
    M6809CPU *subcpu;
    M6809CPU *audiocpu;
    M6803CPU *mcu;

    /* Hardware state */
    uint32_t c117_offsets[2][8];
    uint8_t  subres;
    uint8_t  shared_ram[0x8000];
    uint8_t  scratchpad[0x0800];
    uint8_t  triram[0x0800];
    uint8_t  sound_ram[0x2000];
    uint8_t  nvram[0x0800];
    uint8_t  sound_bank;
    uint8_t  mcu_bank;
    uint8_t  mcu_patch_data;
    uint8_t  key_regs[8];
    uint32_t rng_state;
    uint8_t  dipsw;
    uint8_t  control0;
    uint8_t  control1;
    uint8_t  coin_in;
} SplatterHW;

void     splatter_hw_init(SplatterHW *hw,
                          const uint8_t *mainrom,
                          const uint8_t *audiocpu_rom,
                          const uint8_t *mcu_rom,
                          const uint8_t *voice_rom,
                          SplatterVideo *video,
                          SplatterAudio *audio);
void     splatter_hw_attach_cpus(SplatterHW *hw,
                                 M6809CPU *maincpu,
                                 M6809CPU *subcpu,
                                 M6809CPU *audiocpu,
                                 M6803CPU *mcu);
void     splatter_hw_reset(SplatterHW *hw, const DkongConfig *cfg);
void     splatter_hw_apply_config(SplatterHW *hw, const DkongConfig *cfg);
void     splatter_hw_set_inputs(SplatterHW *hw, const GameInputs *in);

/* Dispatch key callbacks for CUS117 multi-window MMU */
uint32_t splatter_c117_dispatch_key_main(const M6809CPU *c, uint16_t pc);
uint32_t splatter_c117_dispatch_key_sub(const M6809CPU *c, uint16_t pc);

/* CPU bus callbacks */
uint8_t  splatter_main_r(M6809CPU *c, uint16_t addr);
void     splatter_main_w(M6809CPU *c, uint16_t addr, uint8_t val);
uint8_t  splatter_sub_r(M6809CPU *c, uint16_t addr);
void     splatter_sub_w(M6809CPU *c, uint16_t addr, uint8_t val);
uint8_t  splatter_audio_cpu_r(M6809CPU *c, uint16_t addr);
void     splatter_audio_cpu_w(M6809CPU *c, uint16_t addr, uint8_t val);

uint8_t  splatter_mcu_r(void *user, uint16_t addr);
void     splatter_mcu_w(void *user, uint16_t addr, uint8_t val);
uint8_t  splatter_mcu_p1_in(void *user);
void     splatter_mcu_p1_out(void *user, uint8_t val);
void     splatter_mcu_p2_out(void *user, uint8_t val);

void     splatter_hw_get_save(const SplatterHW *hw, SplatterHWState *out);
void     splatter_hw_set_save(SplatterHW *hw, const SplatterHWState *in);

#ifdef __cplusplus
}
#endif

#endif /* SPLATTER_HW_H */

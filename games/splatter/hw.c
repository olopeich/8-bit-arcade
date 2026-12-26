#include "hw.h"

#include <string.h>

static uint8_t rng_next_u8(SplatterHW *hw) {
    uint32_t x = hw->rng_state;
    if (x == 0u) x = 0x12345678u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    hw->rng_state = x;
    return (uint8_t)(x & 0xFFu);
}

static inline uint32_t c117_remap(const SplatterHW *hw, int which, uint16_t offset) {
    return (hw->c117_offsets[which][offset >> 13] | (uint32_t)(offset & 0x1FFFu)) & 0x7FFFFFu;
}

static inline uint32_t c117_dispatch_key(const SplatterHW *hw, int which, uint16_t pc) {
    uint32_t vaddr = c117_remap(hw, which, pc);
    if (vaddr >= 0x400000u) {
        uint32_t chip = (vaddr >> 19) & 7u;
        uint32_t phys_page = (chip << 3) | ((vaddr >> 13) & 7u);
        return (phys_page << 16) | (uint32_t)pc;
    }
    return (uint32_t)pc;
}

uint32_t splatter_c117_dispatch_key_main(const M6809CPU *c, uint16_t pc) {
    const SplatterHW *hw = (const SplatterHW *)c->hw_ctx;
    return c117_dispatch_key(hw, 0, pc);
}

uint32_t splatter_c117_dispatch_key_sub(const M6809CPU *c, uint16_t pc) {
    const SplatterHW *hw = (const SplatterHW *)c->hw_ctx;
    return c117_dispatch_key(hw, 1, pc);
}

static uint8_t key_cus181_r(SplatterHW *hw, uint16_t off) {
    /* MAME init_splatter: key_type_3_init(181, 3, 4, -1, -1, -1, -1) */
    int op = (off & 0x70u) >> 4;
    if (op == 3) return 181u;
    if (op == 4) return rng_next_u8(hw);
    return 0u;
}

static void key_cus181_w(SplatterHW *hw, uint16_t off, uint8_t val) {
    hw->key_regs[(off & 0x70u) >> 4] = val;
}

static uint8_t virtual_r(SplatterHW *hw, uint32_t vaddr) {
    vaddr &= 0x7FFFFFu;
    if (vaddr >= 0x400000u) {
        uint32_t chip = (vaddr >> 19) & 7u;
        uint32_t off  = (chip << 16) | (vaddr & 0xFFFFu);
        return (off < SPLATTER_MAINROM_SIZE) ? hw->mainrom[off] : 0xFFu;
    }
    if (vaddr >= 0x300000u && vaddr <= 0x307FFFu) {
        return hw->shared_ram[vaddr & 0x7FFFu];
    }
    if (vaddr >= 0x2FF000u && vaddr <= 0x2FFFFFu) {
        return hw->triram[vaddr & 0x07FFu];
    }
    if (vaddr >= 0x2FE000u && vaddr <= 0x2FEFFFu) {
        uint64_t cyc = hw->maincpu ? hw->maincpu->cycles : 0u;
        return splatter_audio_cus30_r(hw->audio, cyc, (uint16_t)(vaddr & 0x03FFu));
    }
    if (vaddr >= 0x2FD000u && vaddr <= 0x2FDFFFu) {
        return splatter_video_c123_ctrl_r(hw->video, (uint16_t)(vaddr & 0x001Fu));
    }
    if (vaddr >= 0x2FC800u && vaddr <= 0x2FCFFFu) {
        return splatter_video_spriteram_r(hw->video, (uint16_t)(vaddr & 0x07FFu));
    }
    if (vaddr >= 0x2FC000u && vaddr <= 0x2FC7FFu) {
        return hw->scratchpad[vaddr & 0x07FFu];
    }
    if (vaddr >= 0x2F8000u && vaddr <= 0x2F9FFFu) {
        return key_cus181_r(hw, (uint16_t)(vaddr & 0x1FFFu));
    }
    if (vaddr >= 0x2F0000u && vaddr <= 0x2F7FFFu) {
        return splatter_video_c123_vram_r(hw->video, (uint16_t)(vaddr & 0x7FFFu));
    }
    if (vaddr >= 0x2E0000u && vaddr <= 0x2E7FFFu) {
        return splatter_video_c116_r(hw->video, (uint16_t)(vaddr & 0x7FFFu));
    }
    return 0xFFu;
}

static void virtual_w(SplatterHW *hw, uint32_t vaddr, uint8_t val) {
    vaddr &= 0x7FFFFFu;
    if (vaddr >= 0x300000u && vaddr <= 0x307FFFu) {
        hw->shared_ram[vaddr & 0x7FFFu] = val;
    } else if (vaddr >= 0x2FF000u && vaddr <= 0x2FFFFFu) {
        hw->triram[vaddr & 0x07FFu] = val;
    } else if (vaddr >= 0x2FE000u && vaddr <= 0x2FEFFFu) {
        uint64_t cyc = hw->maincpu ? hw->maincpu->cycles : 0u;
        splatter_audio_cus30_w(hw->audio, cyc, (uint16_t)(vaddr & 0x03FFu), val);
    } else if (vaddr >= 0x2FD000u && vaddr <= 0x2FDFFFu) {
        splatter_video_c123_ctrl_w(hw->video, (uint16_t)(vaddr & 0x001Fu), val);
    } else if (vaddr >= 0x2FC800u && vaddr <= 0x2FCFFFu) {
        splatter_video_spriteram_w(hw->video, (uint16_t)(vaddr & 0x07FFu), val);
    } else if (vaddr >= 0x2FC000u && vaddr <= 0x2FC7FFu) {
        hw->scratchpad[vaddr & 0x07FFu] = val;
    } else if (vaddr >= 0x2F8000u && vaddr <= 0x2F9FFFu) {
        key_cus181_w(hw, (uint16_t)(vaddr & 0x1FFFu), val);
    } else if (vaddr >= 0x2F0000u && vaddr <= 0x2F7FFFu) {
        splatter_video_c123_vram_w(hw->video, (uint16_t)(vaddr & 0x7FFFu), val);
    } else if (vaddr >= 0x2E0000u && vaddr <= 0x2E7FFFu) {
        splatter_video_c116_w(hw->video, (uint16_t)(vaddr & 0x7FFFu), val);
    }
    /* 0x2C0000..0x2C1FFF (_3dcs_w) and ROM writes are ignored. */
}

static void splatter_subres_cb(SplatterHW *hw, uint8_t new_subres) {
    uint8_t prev = hw->subres;
    if (new_subres != prev) {
        hw->mcu_patch_data = 0u;
        hw->subres = new_subres;
    }
    if (new_subres && !prev) {
        uint64_t sync_cyc = hw->maincpu ? hw->maincpu->cycles : 0u;
        if (hw->subcpu) {
            m6809_reset(hw->subcpu);
            hw->subcpu->cycles = sync_cyc;
        }
        if (hw->audiocpu) {
            m6809_reset(hw->audiocpu);
            hw->audiocpu->cycles = sync_cyc;
        }
        if (hw->mcu) {
            m6803_reset(hw->mcu);
            hw->mcu->timer_enabled = 1u;
            hw->mcu->cycles = sync_cyc;
            hw->mcu->timer_last_cyc = sync_cyc;
        }
    }
}

static void c117_bankswitch(SplatterHW *hw, int which, int bank_idx, int a0, uint8_t val) {
    uint32_t *b = &hw->c117_offsets[which][bank_idx];
    if (a0 == 0) {
        *b = (*b & 0x1FE000u) | ((uint32_t)(val & 0x03u) * 0x200000u);
    } else {
        *b = (*b & 0x600000u) | ((uint32_t)val * 0x2000u);
    }
}

static void c117_reg_w(SplatterHW *hw, int which, uint16_t offset, uint8_t val) {
    int reg = (offset >> 9) & 0x0F;
    switch (reg) {
        case 0: case 1: case 2: case 3:
        case 4: case 5: case 6: case 7:
            c117_bankswitch(hw, which, reg, offset & 1, val);
            break;
        case 8: /* 0xF000 - SUBRES (main only) */
            if (which == 0) {
                splatter_subres_cb(hw, (uint8_t)(val & 1u));
            }
            break;
        case 9: /* 0xF200 - watchdog kick */
            break;
        case 11: /* 0xF600 - IRQ ack */
            if (which == 0 && hw->maincpu) m6809_set_irq(hw->maincpu, 0);
            if (which == 1 && hw->subcpu)  m6809_set_irq(hw->subcpu, 0);
            break;
        case 12: /* 0xF800 - FIRQ ack */
            if (which == 0 && hw->maincpu) m6809_set_firq(hw->maincpu, 0);
            if (which == 1 && hw->subcpu)  m6809_set_firq(hw->subcpu, 0);
            break;
        case 13: /* 0xFA00 - assert FIRQ on sub CPU (main only) */
            if (which == 0 && hw->subcpu) {
                m6809_set_firq(hw->subcpu, 1);
            }
            break;
        case 14: /* 0xFC00 - set sub CPU bank 7 (main only) */
            if (which == 0) {
                hw->c117_offsets[1][7] = 0x600000u | ((uint32_t)val * 0x2000u);
            }
            break;
        default:
            break;
    }
}

uint8_t splatter_main_r(M6809CPU *c, uint16_t addr) {
    SplatterHW *hw = (SplatterHW *)c->hw_ctx;
    return virtual_r(hw, c117_remap(hw, 0, addr));
}

void splatter_main_w(M6809CPU *c, uint16_t addr, uint8_t val) {
    SplatterHW *hw = (SplatterHW *)c->hw_ctx;
    if (addr < 0xE000u) {
        virtual_w(hw, c117_remap(hw, 0, addr), val);
    } else {
        c117_reg_w(hw, 0, addr, val);
    }
}

uint8_t splatter_sub_r(M6809CPU *c, uint16_t addr) {
    SplatterHW *hw = (SplatterHW *)c->hw_ctx;
    return virtual_r(hw, c117_remap(hw, 1, addr));
}

void splatter_sub_w(M6809CPU *c, uint16_t addr, uint8_t val) {
    SplatterHW *hw = (SplatterHW *)c->hw_ctx;
    if (addr < 0xE000u) {
        virtual_w(hw, c117_remap(hw, 1, addr), val);
    } else {
        c117_reg_w(hw, 1, addr, val);
    }
}

uint8_t splatter_audio_cpu_r(M6809CPU *c, uint16_t addr) {
    SplatterHW *hw = (SplatterHW *)c->hw_ctx;
    if (addr < 0x4000u) {
        uint32_t off = ((uint32_t)(hw->sound_bank & 7u) << 14) | addr;
        return (off < SPLATTER_AUDIOROM_SIZE) ? hw->audiocpu_rom[off] : 0xFFu;
    }
    if (addr == 0x4000u || addr == 0x4001u) {
        return splatter_audio_ym_r(hw->audio, c->cycles, addr);
    }
    if (addr >= 0x5000u && addr <= 0x5FFFu) {
        return splatter_audio_cus30_r(hw->audio, c->cycles, (uint16_t)(addr & 0x03FFu));
    }
    if (addr >= 0x7000u && addr <= 0x7FFFu) {
        return hw->triram[addr & 0x07FFu];
    }
    if (addr >= 0x8000u && addr <= 0x9FFFu) {
        return hw->sound_ram[addr & 0x1FFFu];
    }
    if (addr >= 0xC000u) {
        return hw->audiocpu_rom[addr - 0xC000u];
    }
    return 0xFFu;
}

void splatter_audio_cpu_w(M6809CPU *c, uint16_t addr, uint8_t val) {
    SplatterHW *hw = (SplatterHW *)c->hw_ctx;
    if (addr == 0x4000u || addr == 0x4001u) {
        splatter_audio_ym_w(hw->audio, c->cycles, addr, val);
    } else if (addr >= 0x5000u && addr <= 0x5FFFu) {
        splatter_audio_cus30_w(hw->audio, c->cycles, (uint16_t)(addr & 0x03FFu), val);
    } else if (addr >= 0x7000u && addr <= 0x7FFFu) {
        hw->triram[addr & 0x07FFu] = val;
    } else if (addr >= 0x8000u && addr <= 0x9FFFu) {
        hw->sound_ram[addr & 0x1FFFu] = val;
    } else if (addr == 0xC000u || addr == 0xC001u) {
        hw->sound_bank = (uint8_t)((val & 0x70u) >> 4);
    } else if (addr == 0xE000u) {
        m6809_set_irq(c, 0);
    }
}

static uint8_t dsw_r(const SplatterHW *hw, uint16_t off) {
    /* LS257 mux + bitswap<4>(nib, 0,1,2,3) | 0xF0 */
    uint8_t nib = (off & 2u) ? (uint8_t)(hw->dipsw >> 4) : (uint8_t)(hw->dipsw & 0x0Fu);
    uint8_t rev = (uint8_t)(((nib & 1u) << 3) | ((nib & 2u) << 1) | ((nib & 4u) >> 1) | ((nib & 8u) >> 3));
    return (uint8_t)(0xF0u | rev);
}

static void mcu_bankswitch_w(SplatterHW *hw, uint8_t data) {
    uint8_t bank;
    switch (data & 0xFCu) {
        case 0xF8u: bank = 0u;  data ^= 2u; break; /* ROM 0, A16 inverted */
        case 0xF4u: bank = 4u;  break;
        case 0xECu: bank = 8u;  break;
        case 0xDCu: bank = 12u; break;
        case 0xBCu: bank = 16u; break;
        case 0x7Cu: bank = 20u; break;
        default:    bank = 0u;  break;
    }
    hw->mcu_bank = (uint8_t)(bank + (data & 3u));
}

uint8_t splatter_mcu_r(void *user, uint16_t addr) {
    SplatterHW *hw = (SplatterHW *)user;
    if (addr >= 0xF000u) {
        return hw->mcu_rom[addr - 0xF000u];
    }
    if (addr >= 0x1000u && addr <= 0x1003u) {
        return dsw_r(hw, (uint16_t)(addr - 0x1000u));
    }
    if (addr == 0x1400u) {
        return hw->control0;
    }
    if (addr == 0x1401u) {
        return hw->control1;
    }
    if (addr >= 0x4000u && addr <= 0xBFFFu) {
        uint32_t off = ((uint32_t)hw->mcu_bank << 15) | (uint32_t)(addr - 0x4000u);
        return (off < SPLATTER_VOICEROM_SIZE) ? hw->voice_rom[off] : 0x00u;
    }
    if (addr >= 0xC000u && addr <= 0xC7FFu) {
        return hw->triram[addr - 0xC000u];
    }
    if (addr >= 0xC800u && addr <= 0xCFFFu) {
        return hw->nvram[addr - 0xC800u];
    }
    return 0xFFu;
}

void splatter_mcu_w(void *user, uint16_t addr, uint8_t val) {
    SplatterHW *hw = (SplatterHW *)user;
    if (addr == 0xC000u) {
        /* MAME mcu_patch_w: ignore subsequent MCU writes to 0xC000 once 0xA6 is written */
        if (hw->mcu_patch_data == 0xA6u) {
            return;
        }
        hw->mcu_patch_data = val;
        hw->triram[0] = val;
        return;
    }
    if (addr >= 0xC001u && addr <= 0xC7FFu) {
        hw->triram[addr - 0xC000u] = val;
    } else if (addr >= 0xC800u && addr <= 0xCFFFu) {
        hw->nvram[addr - 0xC800u] = val;
    } else if (addr == 0xD000u) {
        uint64_t cyc = hw->mcu ? hw->mcu->cycles : 0u;
        splatter_audio_dac_w(hw->audio, cyc, 0, val);
    } else if (addr == 0xD400u) {
        uint64_t cyc = hw->mcu ? hw->mcu->cycles : 0u;
        splatter_audio_dac_w(hw->audio, cyc, 1, val);
    } else if (addr == 0xD800u) {
        mcu_bankswitch_w(hw, val);
    } else if (addr == 0xF000u) {
        if (hw->mcu) {
            m6803_set_irq(hw->mcu, 0);
        }
    }
}

uint8_t splatter_mcu_p1_in(void *user) {
    const SplatterHW *hw = (const SplatterHW *)user;
    return hw->coin_in;
}

void splatter_mcu_p1_out(void *user, uint8_t val) {
    (void)user;
    (void)val;
    /* Coin lockout / counters: ignored */
}

void splatter_mcu_p2_out(void *user, uint8_t val) {
    SplatterHW *hw = (SplatterHW *)user;
    uint64_t cyc = hw->mcu ? hw->mcu->cycles : 0u;
    splatter_audio_dac_gain_w(hw->audio, cyc, val);
}

void splatter_hw_init(SplatterHW *hw,
                      const uint8_t *mainrom,
                      const uint8_t *audiocpu_rom,
                      const uint8_t *mcu_rom,
                      const uint8_t *voice_rom,
                      SplatterVideo *video,
                      SplatterAudio *audio) {
    memset(hw, 0, sizeof(*hw));
    hw->mainrom      = mainrom;
    hw->audiocpu_rom = audiocpu_rom;
    hw->mcu_rom      = mcu_rom;
    hw->voice_rom    = voice_rom;
    hw->video        = video;
    hw->audio        = audio;
    hw->dipsw        = 0xFFu;
    hw->control0     = 0xFFu;
    hw->control1     = 0xFFu;
    hw->coin_in      = 0xF8u;
    hw->rng_state    = 0x12345678u;
}

void splatter_hw_attach_cpus(SplatterHW *hw,
                             M6809CPU *maincpu,
                             M6809CPU *subcpu,
                             M6809CPU *audiocpu,
                             M6803CPU *mcu) {
    hw->maincpu  = maincpu;
    hw->subcpu   = subcpu;
    hw->audiocpu = audiocpu;
    hw->mcu      = mcu;
    if (hw->audio) {
        splatter_audio_attach_cpu(hw->audio, audiocpu);
    }
}

void splatter_hw_apply_config(SplatterHW *hw, const DkongConfig *cfg) {
    (void)cfg;
    hw->dipsw = 0xFFu;
}

void splatter_hw_reset(SplatterHW *hw, const DkongConfig *cfg) {
    memset(hw->c117_offsets, 0, sizeof(hw->c117_offsets));
    hw->c117_offsets[0][0] = 0x0180u * 0x2000u;
    hw->c117_offsets[0][1] = 0x0180u * 0x2000u;
    hw->c117_offsets[0][7] = 0x03FFu * 0x2000u;
    hw->c117_offsets[1][0] = 0x0180u * 0x2000u;
    hw->c117_offsets[1][7] = 0x03FFu * 0x2000u;

    hw->subres         = 0u;
    memset(hw->shared_ram, 0, sizeof(hw->shared_ram));
    memset(hw->scratchpad, 0, sizeof(hw->scratchpad));
    memset(hw->triram, 0, sizeof(hw->triram));
    memset(hw->sound_ram, 0, sizeof(hw->sound_ram));
    memset(hw->nvram, 0, sizeof(hw->nvram));
    hw->sound_bank     = 0u;
    hw->mcu_bank       = 0u;
    hw->mcu_patch_data = 0u;
    memset(hw->key_regs, 0, sizeof(hw->key_regs));
    hw->rng_state      = 0x12345678u;
    hw->control0       = 0xFFu;
    hw->control1       = 0xFFu;
    hw->coin_in        = 0xF8u;

    splatter_hw_apply_config(hw, cfg);
    splatter_video_reset(hw->video);
    splatter_audio_reset(hw->audio);
}

void splatter_hw_set_inputs(SplatterHW *hw, const GameInputs *in) {
    uint8_t c0 = 0xFFu;
    uint8_t c1 = 0xFFu;
    uint8_t cn = 0xF8u; /* COIN1 = bit 4 active-low; bits 0..2 outputs = 0 */

    if (in) {
        if (in->right)   c0 &= (uint8_t)~0x01u;
        if (in->left)    c0 &= (uint8_t)~0x02u;
        if (in->down)    c0 &= (uint8_t)~0x04u;
        if (in->up)      c0 &= (uint8_t)~0x08u;
        if (in->jump)    c0 &= (uint8_t)~0x10u; /* Btn1: Attack */
        if (in->button2) c0 &= (uint8_t)~0x20u; /* Btn2: Jump */
        if (in->start1)  c0 &= (uint8_t)~0x80u;
        if (in->start2)  c1 &= (uint8_t)~0x80u;
        if (in->coin)    cn &= (uint8_t)~0x10u;
    }

    hw->control0 = c0;
    hw->control1 = c1;
    hw->coin_in  = cn;
}

void splatter_hw_get_save(const SplatterHW *hw, SplatterHWState *out) {
    memcpy(out->c117_offsets, hw->c117_offsets, sizeof(out->c117_offsets));
    out->subres = hw->subres;
    memcpy(out->shared_ram, hw->shared_ram, sizeof(out->shared_ram));
    memcpy(out->scratchpad, hw->scratchpad, sizeof(out->scratchpad));
    memcpy(out->triram, hw->triram, sizeof(out->triram));
    memcpy(out->sound_ram, hw->sound_ram, sizeof(out->sound_ram));
    memcpy(out->nvram, hw->nvram, sizeof(out->nvram));
    out->sound_bank     = hw->sound_bank;
    out->mcu_bank       = hw->mcu_bank;
    out->mcu_patch_data = hw->mcu_patch_data;
    memcpy(out->key_regs, hw->key_regs, sizeof(out->key_regs));
    out->rng_state      = hw->rng_state;
    out->dipsw          = hw->dipsw;
    out->control0       = hw->control0;
    out->control1       = hw->control1;
    out->coin_in        = hw->coin_in;
}

void splatter_hw_set_save(SplatterHW *hw, const SplatterHWState *in) {
    memcpy(hw->c117_offsets, in->c117_offsets, sizeof(hw->c117_offsets));
    hw->subres = in->subres;
    memcpy(hw->shared_ram, in->shared_ram, sizeof(hw->shared_ram));
    memcpy(hw->scratchpad, in->scratchpad, sizeof(hw->scratchpad));
    memcpy(hw->triram, in->triram, sizeof(hw->triram));
    memcpy(hw->sound_ram, in->sound_ram, sizeof(hw->sound_ram));
    memcpy(hw->nvram, in->nvram, sizeof(hw->nvram));
    hw->sound_bank     = in->sound_bank;
    hw->mcu_bank       = in->mcu_bank;
    hw->mcu_patch_data = in->mcu_patch_data;
    memcpy(hw->key_regs, in->key_regs, sizeof(hw->key_regs));
    hw->rng_state      = in->rng_state;
    hw->dipsw          = in->dipsw;
    hw->control0       = in->control0;
    hw->control1       = in->control1;
    hw->coin_in        = in->coin_in;
}

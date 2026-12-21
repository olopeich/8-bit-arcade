#include "hw.h"
#include "video.h"
#include "audio.h"

#include <string.h>

static uint8_t xsleena_cpu_a_read(M6809CPU *c, uint16_t addr) {
    XsleenaHW *hw = (XsleenaHW *)c->hw_ctx;
    switch (addr) {
        case 0x3A00u: return hw->p1_in;
        case 0x3A01u: return hw->p2_in;
        case 0x3A02u: return hw->dsw0;
        case 0x3A03u: return hw->dsw1;
        case 0x3A04u: return taito68705_data_r(&hw->mcu);
        case 0x3A05u: {
            uint8_t mcu_st = (uint8_t)(
                (taito68705_mcu_semaphore_r(&hw->mcu)  ? 0x00u : 0x01u) |
                (taito68705_host_semaphore_r(&hw->mcu) ? 0x00u : 0x02u));
            return (uint8_t)(0xC7u | (mcu_st << 3) | (hw->state.vblank ? 0x20u : 0x00u));
        }
        case 0x3A06u:
            taito68705_reset_w(&hw->mcu, 1);
            taito68705_reset_w(&hw->mcu, 0);
            return 0xFFu;
        default:
            return 0xFFu;
    }
}

static void xsleena_cpu_a_write(M6809CPU *c, uint16_t addr, uint8_t val) {
    XsleenaHW *hw = (XsleenaHW *)c->hw_ctx;

    if (addr >= 0x3C00u && addr <= 0x3DFFu) {
        uint16_t idx = (uint16_t)(addr - 0x3C00u);
        hw->state.palette_base[idx] = val;
        if (hw->video) {
            xsleena_video_update_palette(hw->video, idx,
                                         hw->state.palette_base[idx],
                                         hw->state.palette_ext[idx]);
        }
        return;
    }
    if (addr >= 0x3E00u && addr <= 0x3FFFu) {
        uint16_t idx = (uint16_t)(addr - 0x3E00u);
        hw->state.palette_ext[idx] = val;
        if (hw->video) {
            xsleena_video_update_palette(hw->video, idx,
                                         hw->state.palette_base[idx],
                                         hw->state.palette_ext[idx]);
        }
        return;
    }

    switch (addr) {
        case 0x3A00u:
        case 0x3A01u:
            hw->state.scrollx[1][addr - 0x3A00u] = val;
            break;
        case 0x3A02u:
        case 0x3A03u:
            hw->state.scrolly[1][addr - 0x3A02u] = val;
            break;
        case 0x3A04u:
        case 0x3A05u:
            hw->state.scrollx[0][addr - 0x3A04u] = val;
            break;
        case 0x3A06u:
        case 0x3A07u:
            hw->state.scrolly[0][addr - 0x3A06u] = val;
            break;
        case 0x3A08u:
            hw->state.soundlatch = val;
            hw->state.sound_cmd_count++;
            if (hw->audio) {
                uint64_t oc = (uint64_t)((hw->overclock >= 1u && hw->overclock <= 4u) ? hw->overclock : 1u);
                xsleena_audio_write_latch(hw->audio, val, c->cycles / oc);
            }
            break;
        case 0x3A09u:
            m6809_set_nmi(hw->cpu_a, 0);
            break;
        case 0x3A0Au:
            m6809_set_firq(hw->cpu_a, 0);
            break;
        case 0x3A0Bu:
            m6809_set_irq(hw->cpu_a, 0);
            break;
        case 0x3A0Cu:
            hw->state.irq_b_count++;
            m6809_set_irq(hw->cpu_b, 1);
            break;
        case 0x3A0Du:
            hw->state.flip_screen = (uint8_t)(val & 1u);
            break;
        case 0x3A0Eu:
            hw->state.mcu_cmd_count++;
            taito68705_data_w(&hw->mcu, val);
            break;
        case 0x3A0Fu: {
            hw->state.pri = (uint8_t)(val & 0x07u);
            uint8_t bank = (uint8_t)((val >> 3) & 1u);
            if (bank != c->rom_bank) {
                c->rom_bank = bank;
                memcpy(&c->mem[0x4000], hw->rom_a_banks[bank], 0x4000u);
            }
            break;
        }
        default:
            break;
    }
}

static uint8_t xsleena_cpu_b_read(M6809CPU *c, uint16_t addr) {
    XsleenaHW *hw = (XsleenaHW *)c->hw_ctx;
    if (addr < 0x2000u) {
        return hw->cpu_a->mem[addr];
    }
    return 0xFFu;
}

static void xsleena_cpu_b_write(M6809CPU *c, uint16_t addr, uint8_t val) {
    XsleenaHW *hw = (XsleenaHW *)c->hw_ctx;
    if (addr < 0x2000u) {
        hw->cpu_a->mem[addr] = val;
        return;
    }
    if (addr == 0x2000u) {
        hw->state.irq_a_count++;
        m6809_set_irq(hw->cpu_a, 1);
        return;
    }
    if (addr == 0x2800u) {
        m6809_set_irq(hw->cpu_b, 0);
        return;
    }
    if (addr == 0x3000u) {
        uint8_t bank = (uint8_t)(val & 1u);
        if (bank != c->rom_bank) {
            c->rom_bank = bank;
            memcpy(&c->mem[0x4000], hw->rom_b_banks[bank], 0x4000u);
        }
    }
}

void xsleena_hw_reset(XsleenaHW *hw, M6809CPU *cpu_a, M6809CPU *cpu_b,
                      const uint8_t rom_a_banks[2][0x4000],
                      const uint8_t rom_b_banks[2][0x4000],
                      const uint8_t mcu_rom[0x0800]) {
    memset(&hw->state, 0, sizeof(hw->state));
    hw->cpu_a = cpu_a;
    hw->cpu_b = cpu_b;
    hw->rom_a_banks = rom_a_banks;
    hw->rom_b_banks = rom_b_banks;
    hw->p1_in = 0xFFu;
    hw->p2_in = 0xFFu;
    hw->dsw0      = 0x3Fu;
    hw->dsw1      = 0xFFu;
    hw->overclock = 1u;

    taito68705_init(&hw->mcu, mcu_rom);

    memcpy(&cpu_a->mem[0x4000], rom_a_banks[0], 0x4000u);
    memcpy(&cpu_b->mem[0x4000], rom_b_banks[0], 0x4000u);
}

void xsleena_hw_attach_a(M6809CPU *cpu_a, XsleenaHW *hw) {
    cpu_a->bank_start = 0x4000u;
    cpu_a->bank_end   = 0x8000u;
    cpu_a->hw_read    = xsleena_cpu_a_read;
    cpu_a->hw_write   = xsleena_cpu_a_write;
    cpu_a->hw_ctx     = hw;

    m6809_map_pages(cpu_a, 0x00u, 0x39u, M6809_PAGE_RAM, M6809_PAGE_RAM);
    m6809_map_pages(cpu_a, 0x3Au, 0x3Bu, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(cpu_a, 0x3Cu, 0x3Fu, M6809_PAGE_RAM, M6809_PAGE_RAM_NOTIFY);
    m6809_map_pages(cpu_a, 0x40u, 0xFFu, M6809_PAGE_ROM, M6809_PAGE_ROM);
}

void xsleena_hw_attach_b(M6809CPU *cpu_b, XsleenaHW *hw) {
    cpu_b->bank_start = 0x4000u;
    cpu_b->bank_end   = 0x8000u;
    cpu_b->hw_read    = xsleena_cpu_b_read;
    cpu_b->hw_write   = xsleena_cpu_b_write;
    cpu_b->hw_ctx     = hw;

    m6809_map_pages(cpu_b, 0x00u, 0x3Fu, M6809_PAGE_HW,  M6809_PAGE_HW);
    m6809_map_pages(cpu_b, 0x40u, 0xFFu, M6809_PAGE_ROM, M6809_PAGE_ROM);
}

void xsleena_hw_save_mcu(const Taito68705 *src, XsleenaMcuSave *dst) {
    const M68705 *m = &src->mcu;
    dst->pc                 = m->pc;
    dst->sp                 = m->sp;
    dst->a                  = m->a;
    dst->x                  = m->x;
    dst->cc                 = m->cc;
    dst->irq_line           = m->irq_line;
    dst->timer_irq_line     = m->timer_irq_line;
    dst->pending_interrupts = m->pending_interrupts;
    dst->in_reset           = m->in_reset;
    memcpy(dst->port_input, m->port_input, sizeof(dst->port_input));
    memcpy(dst->port_latch, m->port_latch, sizeof(dst->port_latch));
    memcpy(dst->port_ddr,   m->port_ddr,   sizeof(dst->port_ddr));
    dst->tdr                = m->tdr;
    dst->tcr                = m->tcr;
    dst->prescale           = m->prescale;
    dst->timer_mor_mode     = m->timer_mor_mode;
    dst->timer_divisor      = m->timer_divisor;
    dst->timer_source       = m->timer_source;
    dst->timer_pin          = m->timer_pin;
    dst->timer_edges        = m->timer_edges;
    dst->pcr                = m->pcr;
    memcpy(dst->ram, m->ram, sizeof(dst->ram));
    dst->cycles             = m->cycles;

    dst->latch_driven = src->latch_driven;
    dst->reset_input  = src->reset_input;
    dst->host_flag    = src->host_flag;
    dst->mcu_flag     = src->mcu_flag;
    dst->host_latch   = src->host_latch;
    dst->mcu_latch    = src->mcu_latch;
    dst->pa_output    = src->pa_output;
    dst->pb_output    = src->pb_output;
}

void xsleena_hw_load_mcu(Taito68705 *dst, const XsleenaMcuSave *src) {
    M68705 *m = &dst->mcu;
    m->pc                 = src->pc;
    m->sp                 = src->sp;
    m->a                  = src->a;
    m->x                  = src->x;
    m->cc                 = src->cc;
    m->irq_line           = src->irq_line;
    m->timer_irq_line     = src->timer_irq_line;
    m->pending_interrupts = src->pending_interrupts;
    m->in_reset           = src->in_reset;
    memcpy(m->port_input, src->port_input, sizeof(m->port_input));
    memcpy(m->port_latch, src->port_latch, sizeof(m->port_latch));
    memcpy(m->port_ddr,   src->port_ddr,   sizeof(m->port_ddr));
    m->tdr                = src->tdr;
    m->tcr                = src->tcr;
    m->prescale           = src->prescale;
    m->timer_mor_mode     = src->timer_mor_mode;
    m->timer_divisor      = src->timer_divisor;
    m->timer_source       = src->timer_source;
    m->timer_pin          = src->timer_pin;
    m->timer_edges        = src->timer_edges;
    m->pcr                = src->pcr;
    memcpy(m->ram, src->ram, sizeof(m->ram));
    m->cycles             = src->cycles;

    dst->latch_driven = src->latch_driven;
    dst->reset_input  = src->reset_input;
    dst->host_flag    = src->host_flag;
    dst->mcu_flag     = src->mcu_flag;
    dst->host_latch   = src->host_latch;
    dst->mcu_latch    = src->mcu_latch;
    dst->pa_output    = src->pa_output;
    dst->pb_output    = src->pb_output;
}

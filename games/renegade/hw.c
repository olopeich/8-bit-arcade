#include "hw.h"
#include "audio.h"

#include <string.h>

/* Clean-room Renegade (US, 1986) memory & I/O map matching MAME renegade.cpp:475-505. */

static uint8_t renegade_hw_read(M6502CPU *c, uint16_t addr) {
    RenegadeHW *hw = (RenegadeHW *)c->hw_ctx;

    if (addr >= 0x2200u && addr <= 0x27FFu) {
        return c->mem[0x2000u | (addr & 0x01FFu)];
    }
    if (addr >= 0x3000u && addr <= 0x31FFu) {
        return c->mem[addr];
    }

    switch (addr) {
        case 0x3800u:
            return hw->in0;
        case 0x3801u:
            return hw->in1;
        case 0x3802u: {
            taito68705_run(&hw->mcu, c->cycles / 2u);
            /* MAME renegade.cpp:458-460 & 555-558:
             *   bits 0..1: Difficulty
             *   bits 2..3: P1/P2 Right Attack (active-low)
             *   bit 4:     1 when host semaphore is CLEAR (ready to receive)
             *   bit 5:     1 when MCU semaphore is CLEAR (ready to send)
             *   bit 6:     vblank (active-high)
             *   bit 7:     service1 (active-low, released=1)
             */
            uint8_t mcu_stat = (uint8_t)(
                (taito68705_host_semaphore_r(&hw->mcu) == 0 ? 0x10u : 0x00u) |
                (taito68705_mcu_semaphore_r(&hw->mcu)  == 0 ? 0x20u : 0x00u));
            uint8_t vb = hw->vblank ? 0x40u : 0x00u;
            return (uint8_t)(0x80u | vb | mcu_stat | (hw->btn3_bits & 0x0Cu) | (hw->dsw2_diff & 0x03u));
        }
        case 0x3803u:
            return hw->dsw1;
        case 0x3804u: {
            taito68705_run(&hw->mcu, c->cycles / 2u);
            hw->mcu_reads++;
            return taito68705_data_r(&hw->mcu);
        }
        case 0x3805u:
            taito68705_run(&hw->mcu, c->cycles / 2u);
            taito68705_reset_w(&hw->mcu, 1);
            taito68705_reset_w(&hw->mcu, 0);
            return 0x00u;
        default:
            return 0xFFu;
    }
}

static void renegade_hw_write(M6502CPU *c, uint16_t addr, uint8_t val) {
    RenegadeHW *hw = (RenegadeHW *)c->hw_ctx;

    if (addr >= 0x2200u && addr <= 0x27FFu) {
        c->mem[0x2000u | (addr & 0x01FFu)] = val;
        return;
    }
    if (addr >= 0x3000u && addr <= 0x31FFu) {
        c->mem[addr] = val;
        return;
    }

    switch (addr) {
        case 0x3800u:
            hw->scrollx = (uint16_t)((hw->scrollx & 0xFF00u) | val);
            break;
        case 0x3801u:
            hw->scrollx = (uint16_t)((hw->scrollx & 0x00FFu) | ((uint16_t)val << 8));
            break;
        case 0x3802u:
            hw->sound_cmds++;
            if (hw->audio) {
                renegade_audio_latch_w(hw->audio, c->cycles, val);
            }
            break;
        case 0x3803u:
            hw->flip_screen = (uint8_t)((~val) & 1u);
            break;
        case 0x3804u:
            taito68705_run(&hw->mcu, c->cycles / 2u);
            hw->mcu_writes++;
            taito68705_data_w(&hw->mcu, val);
            break;
        case 0x3805u:
            renegade_hw_apply_bank(c, hw, val & 1u);
            hw->bank_switches++;
            break;
        case 0x3806u:
            m6502_set_nmi(c, 0);
            break;
        case 0x3807u:
            m6502_set_irq(c, 0);
            break;
        default:
            break;
    }
}

void renegade_hw_init(RenegadeHW *hw) {
    hw->rom_bank      = 0u;
    hw->scrollx       = 0u;
    hw->flip_screen   = 0u;
    hw->vblank        = 0u;
    hw->in0           = 0xFFu;
    hw->in1           = 0xFFu;
    hw->btn3_bits     = 0x0Cu;
    hw->dsw1          = 0xBFu; /* 1C/1C, 1 life, 30k bonus, Upright, Flip Off */
    hw->dsw2_diff     = 0x03u; /* Normal */
    hw->coin_prev     = 0u;
    hw->coin_pulse    = 0u;
    hw->nmi_count     = 0u;
    hw->irq_count     = 0u;
    hw->mcu_reads     = 0u;
    hw->mcu_writes    = 0u;
    hw->sound_cmds    = 0u;
    hw->bank_switches = 0u;
    taito68705_init(&hw->mcu, hw->mcu_rom);
    taito68705_reset(&hw->mcu);
}

void renegade_hw_apply_bank(M6502CPU *cpu, RenegadeHW *hw, uint8_t bank) {
    hw->rom_bank = bank & 1u;
    if (hw->banks) {
        memcpy(&cpu->mem[0x4000u], &hw->banks[(uint32_t)hw->rom_bank * 0x4000u], 0x4000u);
    }
}

void renegade_hw_attach(M6502CPU *cpu, RenegadeHW *hw) {
    m6502_map_pages(cpu, 0x00u, 0x21u, M6502_PAGE_RAM, M6502_PAGE_RAM); /* work + FG + sprite RAM */
    m6502_map_pages(cpu, 0x22u, 0x27u, M6502_PAGE_HW,  M6502_PAGE_HW);  /* sprite RAM mirrors */
    m6502_map_pages(cpu, 0x28u, 0x2Fu, M6502_PAGE_RAM, M6502_PAGE_RAM); /* BG tilemap RAM */
    m6502_map_pages(cpu, 0x30u, 0x3Fu, M6502_PAGE_HW,  M6502_PAGE_HW);  /* palette + I/O */
    m6502_map_pages(cpu, 0x40u, 0xFFu, M6502_PAGE_ROM, M6502_PAGE_HW);  /* banked + fixed ROM */

    cpu->hw_read  = renegade_hw_read;
    cpu->hw_write = renegade_hw_write;
    cpu->hw_ctx   = hw;
}

void renegade_hw_save_mcu(const Taito68705 *src, RenegadeMcuSave *dst) {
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

void renegade_hw_load_mcu(Taito68705 *dst, const RenegadeMcuSave *src) {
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

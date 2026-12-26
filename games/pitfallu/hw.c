#include "hw.h"
#include "video.h"
#include "z80_gen.h"

#include <string.h>

/* Exact Sega System 1 scanline timing (MAME system1.cpp:2215, 2230):
 *   MASTER_CLOCK = 20 MHz, Main Z80 = 4 MHz, Pixel clock = 10 MHz
 *   HTOTAL = 640, VTOTAL = 260 -> 60.096154 Hz
 *   256 Z80 cycles per scanline, 66,560 cycles per frame
 *   Sound IRQs at scanlines 32, 96, 160, 224 (4x/frame)
 *   Main VBlank IRQ (IM 1, 0x0038) at scanline 224
 */
#define PITFALLU_CYCLES_PER_LINE 256u
#define PITFALLU_ACTIVE_LINES    224

static void sync_video_to_beam(PitfalluHW *hw, const Z80CPU *c) {
    int cur_line = 0;
    if (c->cycles >= hw->frame_start_cyc) {
        uint64_t rel = (c->cycles - hw->frame_start_cyc) / PITFALLU_CYCLES_PER_LINE;
        cur_line = (rel > PITFALLU_ACTIVE_LINES) ? PITFALLU_ACTIVE_LINES : (int)rel;
    }
    if (hw->video && cur_line > hw->last_rendered_line) {
        pitfallu_video_render_lines(hw->video, c, hw, hw->last_rendered_line, cur_line);
        hw->last_rendered_line = cur_line;
    }
}

static uint8_t pitfallu_hw_read(Z80CPU *c, uint16_t addr) {
    PitfalluHW *hw = (PitfalluHW *)c->user;

    if (addr >= 0xF000u && addr <= 0xF3FFu) {
        sync_video_to_beam(hw, c);
        hw->mix_coll_reads++;
        return (uint8_t)(hw->mix_collide[addr & 0x3Fu] | 0x7Eu | (hw->mix_collide_summary << 7));
    }
    if (addr >= 0xF800u && addr <= 0xFBFFu) {
        sync_video_to_beam(hw, c);
        hw->spr_coll_reads++;
        return (uint8_t)(hw->sprite_collide[addr & 0x3FFu] | 0x7Eu | (hw->sprite_collide_summary << 7));
    }
    return 0xFFu;
}

static void pitfallu_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    PitfalluHW *hw = (PitfalluHW *)c->user;
    (void)val;

    if (addr >= 0xF000u && addr <= 0xF3FFu) {
        sync_video_to_beam(hw, c);
        hw->mix_collide[addr & 0x3Fu] = 0u;
        return;
    }
    if (addr >= 0xF400u && addr <= 0xF7FFu) {
        sync_video_to_beam(hw, c);
        hw->mix_collide_summary = 0u;
        return;
    }
    if (addr >= 0xF800u && addr <= 0xFBFFu) {
        sync_video_to_beam(hw, c);
        hw->sprite_collide[addr & 0x3FFu] = 0u;
        return;
    }
    if (addr >= 0xFC00u) {
        sync_video_to_beam(hw, c);
        hw->sprite_collide_summary = 0u;
        return;
    }
}

static uint8_t pitfallu_port_read(Z80CPU *c, uint16_t port) {
    PitfalluHW *hw = (PitfalluHW *)c->user;
    uint16_t p = port & 0x1Fu;

    switch (p) {
        case 0x00u: case 0x01u: case 0x02u: case 0x03u:
            return hw->p1;
        case 0x04u: case 0x05u: case 0x06u: case 0x07u:
            return hw->p2;
        case 0x08u: case 0x09u: case 0x0Au: case 0x0Bu:
            return hw->system_in;
        case 0x0Cu: case 0x0Eu:
            return hw->swa;
        case 0x0Du: case 0x0Fu:
        case 0x10u: case 0x11u: case 0x12u: case 0x13u:
            return hw->swb;
        case 0x18u:
            return hw->pio_port_a;
        case 0x19u:
            return hw->pio_port_b;
        case 0x1Au: case 0x1Bu:
            return 0xFFu;
        default:
            return 0xFFu;
    }
}

static void pitfallu_port_write(Z80CPU *c, uint16_t port, uint8_t val) {
    PitfalluHW *hw = (PitfalluHW *)c->user;
    uint16_t p = port & 0x1Fu;

    switch (p) {
        case 0x18u: /* Z80 PIO Port A Data -> sound latch + sound Z80 NMI */
            hw->pio_port_a = val;
            hw->pio_sound_writes++;
            if (hw->audio) {
                pitfallu_audio_latch_w(hw->audio, c->cycles, val);
            }
            break;
        case 0x19u: /* Z80 PIO Port B Data -> videomode_w */
            sync_video_to_beam(hw, c);
            hw->pio_port_b = val;
            hw->video_mode = val;
            break;
        case 0x1Au: /* Z80 PIO Port A Control */
            hw->pio_ctrl_a = val;
            break;
        case 0x1Bu: /* Z80 PIO Port B Control */
            hw->pio_ctrl_b = val;
            break;
        default:
            break;
    }
}

void pitfallu_hw_init(PitfalluHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->p1        = 0xFFu;
    hw->p2        = 0xFFu;
    hw->system_in = 0xFFu;
    hw->swa       = 0xFFu;
    hw->swb       = 0xDFu; /* Upright, 3 lives, Stage 1, Continue=Yes, Time=3 min */
}

void pitfallu_hw_attach(Z80CPU *cpu, PitfalluHW *hw) {
    cpu->user       = hw;
    cpu->hw_read    = pitfallu_hw_read;
    cpu->hw_write   = pitfallu_hw_write;
    cpu->port_read  = pitfallu_port_read;
    cpu->port_write = pitfallu_port_write;
    cpu->ram_exec   = NULL;

    /* MAME system1.cpp:753-765 system1_map */
    z80_set_pages(cpu, 0x0000u, 0xBFFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0xC000u, 0xEFFFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0xF000u, 0xFFFFu, Z80_PAGE_HW);
}

void pitfallu_hw_run_frame(Z80CPU *cpu, PitfalluHW *hw, uint64_t target_cycles) {
    static const uint64_t snd_slices[4] = {
        32u * PITFALLU_CYCLES_PER_LINE,  /*  8,192 */
        96u * PITFALLU_CYCLES_PER_LINE,  /* 24,576 */
        160u * PITFALLU_CYCLES_PER_LINE, /* 40,960 */
        224u * PITFALLU_CYCLES_PER_LINE, /* 57,344 (also VBlank) */
    };

    uint64_t base = cpu->cycles;
    hw->frame_start_cyc = base;
    hw->last_rendered_line = 0;

    for (int i = 0; i < 4; i++) {
        uint64_t slice_end = base + snd_slices[i];
        if (slice_end > target_cycles) {
            slice_end = target_cycles;
        }
        if (cpu->cycles < slice_end) {
            game_z80_run(cpu, slice_end);
            if (cpu->missing_hit || cpu->stop) {
                return;
            }
        }
        if (i == 3) {
            /* Render remaining active lines BEFORE VBlank IRQ so collision reads are fresh */
            if (hw->video && hw->last_rendered_line < PITFALLU_ACTIVE_LINES) {
                pitfallu_video_render_lines(hw->video, cpu, hw, hw->last_rendered_line, PITFALLU_ACTIVE_LINES);
                hw->last_rendered_line = PITFALLU_ACTIVE_LINES;
            }
            if (hw->audio) {
                pitfallu_audio_irq_trigger(hw->audio, cpu->cycles);
            }
            cpu->irq_vec = 0x0038u;
            cpu->irq_pending = 1u;
            hw->vblank_irqs++;
        } else if (hw->audio) {
            pitfallu_audio_irq_trigger(hw->audio, cpu->cycles);
        }
    }

    if (cpu->cycles < target_cycles) {
        game_z80_run(cpu, target_cycles);
    }
    if (hw->audio) {
        pitfallu_audio_catchup_ctx(hw->audio, cpu->cycles);
    }
}

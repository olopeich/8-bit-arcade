#include "hw.h"
#include "video.h"
#include "z80_gen.h"

#include <stdio.h>
#include <string.h>

/* Exact Sega System 2 scanline timing (MAME system1.cpp:2215, 2230):
 *   MASTER_CLOCK = 20 MHz, Main Z80 = 4 MHz, Pixel clock = 10 MHz
 *   HTOTAL = 640, VTOTAL = 260 -> 60.096154 Hz
 *   256 Z80 cycles per scanline, 66,560 cycles per frame
 *   Sound IRQs at scanlines 32, 96, 160, 224 (4x/frame)
 *   Main VBlank IRQ (IM 1, 0x0038) at scanline 224
 */
#define CHPLFTB_CYCLES_PER_LINE 256u
#define CHPLFTB_ACTIVE_LINES    224

/* 4 x 16 KB banked main ROM stored outside ChplftbHW to keep save-states compact */
static uint8_t s_banks[CHPLFTB_ROM_BANKS][CHPLFTB_ROM_BANK_SIZE];

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open banked ROM: %s\n", path);
        return 0;
    }
    size_t got = fread(dst, 1, size, fp);
    fclose(fp);
    if (got != size) {
        fprintf(stderr, "[ERROR] Unexpected size in %s: %zu != %zu\n", path, got, size);
        return 0;
    }
    return 1;
}

int chplftb_hw_load_roms(const char *rom_dir) {
    if (!load_exact(rom_dir, "epr-7153.91", &s_banks[0][0], 0x8000u)) return 0; /* Banks 0 & 1 */
    if (!load_exact(rom_dir, "epr-7154.92", &s_banks[2][0], 0x8000u)) return 0; /* Banks 2 & 3 */
    return 1;
}

static void on_sound_ack(void *user) {
    ChplftbHW *hw = (ChplftbHW *)user;
    if (hw) {
        hw->ppi_obfa = 1u;
    }
}

static void sync_video_to_beam(ChplftbHW *hw, const Z80CPU *c) {
    int cur_line = 0;
    if (c->cycles >= hw->frame_start_cyc) {
        uint64_t rel = (c->cycles - hw->frame_start_cyc) / CHPLFTB_CYCLES_PER_LINE;
        cur_line = (rel > CHPLFTB_ACTIVE_LINES) ? CHPLFTB_ACTIVE_LINES : (int)rel;
    }
    if (hw->video && cur_line > hw->last_rendered_line) {
        chplftb_video_render_lines(hw->video, c, hw, hw->last_rendered_line, cur_line);
        hw->last_rendered_line = cur_line;
    }
}

static void apply_sound_control(ChplftbHW *hw, const Z80CPU *c, uint8_t val) {
    /* MAME system1.cpp:2307: out_pc_callback -> sound_control_w(val ^ 0x01) */
    uint8_t sc = (uint8_t)(val ^ 0x01u);
    hw->sound_mute = (uint8_t)(sc & 1u);
    hw->vram_bank = sc;
    if (hw->audio) {
        chplftb_audio_set_hw_mute(hw->audio, c->cycles, hw->sound_mute);
    }
}

static uint8_t chplftb_hw_read(Z80CPU *c, uint16_t addr) {
    ChplftbHW *hw = (ChplftbHW *)c->user;

    if (addr >= 0xE000u && addr <= 0xEFFFu) {
        uint32_t off = (((uint32_t)(hw->vram_bank >> 1) & 3u) << 12) | (uint32_t)(addr & 0x0FFFu);
        return hw->vram[off];
    }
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

static void chplftb_hw_write(Z80CPU *c, uint16_t addr, uint8_t val) {
    ChplftbHW *hw = (ChplftbHW *)c->user;

    if (addr >= 0xE000u && addr <= 0xEFFFu) {
        uint32_t off = (((uint32_t)(hw->vram_bank >> 1) & 3u) << 12) | (uint32_t)(addr & 0x0FFFu);
        /* Force partial update when BG page selection registers change (system1_v.cpp:354) */
        if (off >= 0x740u && off < 0x748u && (off & 1u) == 0u) {
            sync_video_to_beam(hw, c);
        }
        hw->vram[off] = val;
        return;
    }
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

static uint8_t chplftb_port_read(Z80CPU *c, uint16_t port) {
    ChplftbHW *hw = (ChplftbHW *)c->user;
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
        case 0x14u: /* 8255 PPI Port A */
            return hw->ppi_port_a;
        case 0x15u: /* 8255 PPI Port B */
            return hw->ppi_port_b;
        case 0x16u: /* 8255 PPI Port C (Mode 2 /OBFA on bit 7) */
            return (uint8_t)((hw->ppi_port_c & 0x07u) | (hw->ppi_obfa ? 0x80u : 0x00u));
        case 0x17u:
            return 0xFFu;
        default:
            return 0xFFu;
    }
}

static void chplftb_port_write(Z80CPU *c, uint16_t port, uint8_t val) {
    ChplftbHW *hw = (ChplftbHW *)c->user;
    uint16_t p = port & 0x1Fu;

    switch (p) {
        case 0x14u: /* 8255 PPI Port A -> sound latch + /OBFA low -> sound Z80 NMI */
            hw->ppi_port_a = val;
            hw->ppi_obfa = 0u;
            hw->ppi_sound_writes++;
            if (hw->audio) {
                chplftb_audio_latch_w(hw->audio, c->cycles, val);
            }
            break;
        case 0x15u: { /* 8255 PPI Port B -> videomode_w + ROM bank (bits 2-3) */
            sync_video_to_beam(hw, c);
            hw->ppi_port_b = val;
            hw->video_mode = val;
            uint8_t b = (uint8_t)((val >> 2) & 0x03u);
            hw->rom_bank = b;
            if (c->rom_bank != b) {
                c->rom_bank = b;
                memcpy(&c->mem[0x8000u], s_banks[b], CHPLFTB_ROM_BANK_SIZE);
                hw->bank_switches++;
            }
            break;
        }
        case 0x16u: /* 8255 PPI Port C -> sound_control_w(val ^ 0x01) */
            hw->ppi_port_c = val;
            apply_sound_control(hw, c, val);
            break;
        case 0x17u: /* 8255 PPI Control / BSR */
            if (val & 0x80u) {
                hw->ppi_ctrl = val;
                hw->ppi_obfa = 1u;
            } else {
                uint8_t bit = (uint8_t)((val >> 1) & 0x07u);
                if (val & 1u) {
                    hw->ppi_port_c |= (uint8_t)(1u << bit);
                } else {
                    hw->ppi_port_c &= (uint8_t)~(1u << bit);
                }
                apply_sound_control(hw, c, hw->ppi_port_c);
            }
            break;
        default:
            break;
    }
}

/* Choplifter copies its ROM/RAM power-on self-test routine to 0xC000 and runs JP 0xC000.
 * During gameplay, entity slots in work RAM (0xC300..0xCFFF) store a 1-byte RET (0xC9)
 * or a 3-byte JP nn trampoline (0xC3 lo hi) invoked via JP (IX).
 */
static int chplftb_ram_exec(Z80CPU *c, uint16_t pc) {
    ChplftbHW *hw = (ChplftbHW *)c->user;
    if (pc == 0xC000u) {
        memset(&c->mem[0xC000u], 0, 0x2000u);
        memset(hw->vram, 0, sizeof(hw->vram));
        hw->vram[0x0FFEu] = 0x4Fu; /* 'O' */
        hw->vram[0x0FFFu] = 0x4Bu; /* 'K' */
        hw->ppi_port_c = 0x00u;
        hw->vram_bank = 0x01u;
        hw->sound_mute = 1u;
        hw->ppi_port_b |= 0x0Cu;
        hw->rom_bank = 3u;
        c->rom_bank = 3u;
        memcpy(&c->mem[0x8000u], s_banks[3], CHPLFTB_ROM_BANK_SIZE);
        c->pc = 0x0013u;
        c->cycles += 1000u;
        hw->ram_exec_hits++;
        return 1;
    }
    if (pc >= 0xC200u && pc < 0xD000u) {
        uint8_t op = c->mem[pc];
        if (op == 0xC3u) { /* JP nn */
            c->pc = (uint16_t)(c->mem[(uint16_t)(pc + 1u)] | ((uint16_t)c->mem[(uint16_t)(pc + 2u)] << 8));
            c->cycles += 10u;
            hw->ram_exec_hits++;
            return 1;
        }
        if (op == 0xC9u) { /* RET */
            c->pc = rt_pop16(c);
            c->cycles += 10u;
            hw->ram_exec_hits++;
            return 1;
        }
    }
    return 0;
}

void chplftb_hw_init(ChplftbHW *hw) {
    memset(hw, 0, sizeof(*hw));
    hw->p1         = 0xFFu;
    hw->p2         = 0xFFu;
    hw->system_in  = 0xFFu;
    hw->swa        = 0xDCu; /* Upright, Demo On, 3 lives, 20k bonus, Hard */
    hw->swb        = 0xFFu; /* 1C/1C on both coin slots */
    hw->ppi_obfa   = 1u;
    hw->sound_mute = 1u;
    hw->vram_bank  = 0x01u;
    /* Mark power-on IC CHECK as already passed ("OK" at 0xEFFE) so boot enters
     * the title screen immediately instead of spinning ~40 s on the cold RAM test. */
    hw->vram[0x0FFEu] = 0x4Fu;
    hw->vram[0x0FFFu] = 0x4Bu;
}

void chplftb_hw_attach(Z80CPU *cpu, ChplftbHW *hw) {
    cpu->bank_start = 0x8000u;
    cpu->bank_end   = 0xC000u;
    cpu->rom_bank   = (uint8_t)(hw->rom_bank & 0x03u);
    memcpy(&cpu->mem[0x8000u], s_banks[cpu->rom_bank], CHPLFTB_ROM_BANK_SIZE);

    cpu->user       = hw;
    cpu->hw_read    = chplftb_hw_read;
    cpu->hw_write   = chplftb_hw_write;
    cpu->port_read  = chplftb_port_read;
    cpu->port_write = chplftb_port_write;
    cpu->ram_exec   = chplftb_ram_exec;

    if (hw->audio) {
        chplftb_audio_set_ack_cb(hw->audio, on_sound_ack, hw);
    }

    /* MAME system1.cpp:753-765 system1_map (with 16 KB banked VRAM at 0xE000..0xEFFF) */
    z80_set_pages(cpu, 0x0000u, 0xBFFFu, Z80_PAGE_ROM);
    z80_set_pages(cpu, 0xC000u, 0xDFFFu, Z80_PAGE_RAM);
    z80_set_pages(cpu, 0xE000u, 0xFFFFu, Z80_PAGE_HW);
}

void chplftb_hw_run_frame(Z80CPU *cpu, ChplftbHW *hw, uint64_t target_cycles) {
    static const uint64_t snd_slices[4] = {
        32u * CHPLFTB_CYCLES_PER_LINE,  /*  8,192 */
        96u * CHPLFTB_CYCLES_PER_LINE,  /* 24,576 */
        160u * CHPLFTB_CYCLES_PER_LINE, /* 40,960 */
        224u * CHPLFTB_CYCLES_PER_LINE, /* 57,344 (also VBlank) */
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
            if (hw->video && hw->last_rendered_line < CHPLFTB_ACTIVE_LINES) {
                chplftb_video_render_lines(hw->video, cpu, hw, hw->last_rendered_line, CHPLFTB_ACTIVE_LINES);
                hw->last_rendered_line = CHPLFTB_ACTIVE_LINES;
            }
            if (hw->audio) {
                chplftb_audio_irq_trigger(hw->audio, cpu->cycles);
            }
            cpu->irq_vec = 0x0038u;
            cpu->irq_pending = 1u;
            hw->vblank_irqs++;
        } else if (hw->audio) {
            chplftb_audio_irq_trigger(hw->audio, cpu->cycles);
        }
    }

    if (cpu->cycles < target_cycles) {
        game_z80_run(cpu, target_cycles);
    }
    if (hw->audio) {
        chplftb_audio_catchup_ctx(hw->audio, cpu->cycles);
    }
}

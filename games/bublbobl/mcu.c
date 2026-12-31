#include "mcu.h"
#include "m6803_mcu_gen.h"

#include <stdio.h>
#include <string.h>

static uint8_t mcu_ext_read(void *user, uint16_t addr) {
    BublboblMCU *m = (BublboblMCU *)user;

    if (addr < 0x0020u) {
        switch (addr) {
            case 0x0000u: return m->ddr1;
            case 0x0001u: return m->ddr2;
            case 0x0002u: {
                uint8_t ext = m->in0;
                return (uint8_t)((ext & (uint8_t)~m->ddr1) | (m->p1_data & m->ddr1));
            }
            case 0x0003u: {
                return (uint8_t)((0xFFu & (uint8_t)~m->ddr2) | (m->p2_data & m->ddr2));
            }
            case 0x0004u: return m->ddr3;
            case 0x0005u: return m->ddr4;
            case 0x0006u: {
                uint8_t v = (uint8_t)((m->port3_in & (uint8_t)~m->ddr3) | (m->p3_data & m->ddr3));
                /* Reading port 3 clears IS3 flag if P3CSR was read (MC6801 behavior) */
                m->p3csr &= (uint8_t)~0x80u;
                return v;
            }
            case 0x0007u: {
                return (uint8_t)((0xFFu & (uint8_t)~m->ddr4) | (m->p4_data & m->ddr4));
            }
            case 0x0008u:
                m6803_timer_sync(&m->cpu);
                m->cpu.pending_tcsr = 0u;
                return m->cpu.tcsr;
            case 0x0009u:
                m6803_timer_sync(&m->cpu);
                if (!(m->cpu.pending_tcsr & M6803_TCSR_TOF)) {
                    m->cpu.tcsr &= (uint8_t)~M6803_TCSR_TOF;
                }
                return (uint8_t)(m->cpu.timer_cnt >> 8);
            case 0x000Au:
                m6803_timer_sync(&m->cpu);
                return (uint8_t)(m->cpu.timer_cnt & 0xFFu);
            case 0x000Bu:
                return (uint8_t)(m->cpu.timer_ocr >> 8);
            case 0x000Cu:
                return (uint8_t)(m->cpu.timer_ocr & 0xFFu);
            case 0x000Fu:
                return m->p3csr;
            default:
                return m->u4_regs[addr];
        }
    }

    /* MC6801U4 internal 192-byte RAM (0x0040..0x00FF) */
    if (addr >= 0x0040u && addr <= 0x00FFu) {
        return m->ram[addr - 0x0040u];
    }

    if (addr >= 0xF000u) {
        return m->rom64k[addr];
    }

    return 0xFFu;
}

static void mcu_ext_write(void *user, uint16_t addr, uint8_t val) {
    BublboblMCU *m = (BublboblMCU *)user;

    if (addr < 0x0020u) {
        switch (addr) {
            case 0x0000u:
                m->ddr1 = val;
                return;
            case 0x0001u:
                m->ddr2 = val;
                return;
            case 0x0002u: {
                m->p1_data = val;
                uint8_t out = (uint8_t)((val & m->ddr1) | (uint8_t)~m->ddr1);
                /* bit 6: high->low triggers IRQ (IM 2) on main CPU */
                if ((m->p1_out & 0x40u) && !(out & 0x40u)) {
                    m->irq_triggers++;
                    if (m->trigger_main_irq) {
                        m->trigger_main_irq(m->host_user);
                    }
                }
                m->p1_out = out;
                return;
            }
            case 0x0003u: {
                m->p2_data = val;
                uint8_t out = (uint8_t)((val & m->ddr2) | (uint8_t)~m->ddr2);
                /* bit 4: low->high clocks shared RAM / muxed port access via PAL A78-04.12 */
                if (!(m->p2_out & 0x10u) && (out & 0x10u)) {
                    uint16_t sh_addr = (uint16_t)((uint16_t)m->p4_out | ((uint16_t)(out & 0x0Fu) << 8));
                    if (m->p1_out & 0x80u) {
                        /* Read from input mux or shared RAM */
                        if ((sh_addr & 0x0800u) == 0u) {
                            m->port3_in = m->read_mux_port ? m->read_mux_port(m->host_user, sh_addr & 3) : 0xFFu;
                        } else if ((sh_addr & 0x0C00u) == 0x0C00u && m->mcu_sharedram) {
                            m->port3_in = m->mcu_sharedram[sh_addr & 0x03FFu];
                            m->shram_reads++;
                        }
                        /* Pulse IS3 flag in P3CSR (bit 7) */
                        m->p3csr |= 0x80u;
                    } else {
                        /* Write to shared RAM */
                        if ((sh_addr & 0x0C00u) == 0x0C00u && m->mcu_sharedram) {
                            m->mcu_sharedram[sh_addr & 0x03FFu] = m->p3_out;
                            m->shram_writes++;
                        }
                    }
                }
                m->p2_out = out;
                return;
            }
            case 0x0004u:
                m->ddr3 = val;
                return;
            case 0x0005u:
                m->ddr4 = val;
                return;
            case 0x0006u:
                m->p3_data = val;
                m->p3_out = (uint8_t)((val & m->ddr3) | (uint8_t)~m->ddr3);
                return;
            case 0x0007u:
                m->p4_data = val;
                m->p4_out = (uint8_t)((val & m->ddr4) | (uint8_t)~m->ddr4);
                return;
            case 0x0008u:
                m6803_timer_sync(&m->cpu);
                m->cpu.tcsr = (uint8_t)((m->cpu.tcsr & 0xE0u) | (val & 0x1Fu));
                m->cpu.pending_tcsr = 0u;
                return;
            case 0x0009u:
                m->cpu.latch09 = val;
                return;
            case 0x000Au:
                m6803_timer_sync(&m->cpu);
                m->cpu.timer_cnt = (uint16_t)(((uint16_t)m->cpu.latch09 << 8) | val);
                return;
            case 0x000Bu:
                m6803_timer_sync(&m->cpu);
                m->cpu.timer_ocr = (uint16_t)((m->cpu.timer_ocr & 0x00FFu) | ((uint16_t)val << 8));
                if (!(m->cpu.pending_tcsr & M6803_TCSR_OCF)) {
                    m->cpu.tcsr &= (uint8_t)~M6803_TCSR_OCF;
                }
                return;
            case 0x000Cu:
                m6803_timer_sync(&m->cpu);
                m->cpu.timer_ocr = (uint16_t)((m->cpu.timer_ocr & 0xFF00u) | val);
                if (!(m->cpu.pending_tcsr & M6803_TCSR_OCF)) {
                    m->cpu.tcsr &= (uint8_t)~M6803_TCSR_OCF;
                }
                return;
            case 0x000Fu:
                /* Bit 7 (IS3) is read-only; preserve it */
                m->p3csr = (uint8_t)((m->p3csr & 0x80u) | (val & 0x7Fu));
                return;
            default:
                m->u4_regs[addr] = val;
                return;
        }
    }

    if (addr >= 0x0040u && addr <= 0x00FFu) {
        m->ram[addr - 0x0040u] = val;
    }
}

int bublbobl_mcu_load_rom(BublboblMCU *m, const char *rom_dir) {
    memset(m, 0, sizeof(*m));
    char path[512];
    snprintf(path, sizeof(path), "%s/a78-01.17", rom_dir);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open MCU ROM: %s\n", path);
        return 0;
    }
    memset(m->rom64k, 0xFF, sizeof(m->rom64k));
    size_t got = fread(&m->rom64k[0xF000], 1, 0x1000, fp);
    fclose(fp);
    if (got != 0x1000) {
        fprintf(stderr, "[ERROR] Unexpected size in %s: %zu != 4096\n", path, got);
        return 0;
    }
    m->in0 = 0x03u;
    bublbobl_mcu_reset(m);
    return 1;
}

void bublbobl_mcu_attach(BublboblMCU *m, uint8_t *mcu_sharedram,
                         BublboblMainIrqFn irq_cb, BublboblMuxReadFn mux_cb, void *host_user) {
    m->mcu_sharedram    = mcu_sharedram;
    m->trigger_main_irq = irq_cb;
    m->read_mux_port    = mux_cb;
    m->host_user        = host_user;

    m->cpu.rom          = m->rom64k;
    m->cpu.ext_io_mode  = 1u;
    m->cpu.timer_enabled = 1u;
    m->cpu.ext_read     = mcu_ext_read;
    m->cpu.ext_write    = mcu_ext_write;
    m->cpu.user         = m;
}

void bublbobl_mcu_reset(BublboblMCU *m) {
    uint64_t prev_cyc = m->cpu.cycles;
    memset(&m->cpu, 0, sizeof(m->cpu));
    m->cpu.rom           = m->rom64k;
    m->cpu.ext_io_mode   = 1u;
    m->cpu.timer_enabled = 1u;
    m->cpu.ext_read      = mcu_ext_read;
    m->cpu.ext_write     = mcu_ext_write;
    m->cpu.user          = m;
    m6803_reset(&m->cpu);
    m->cpu.cycles         = prev_cyc;
    m->cpu.timer_last_cyc = prev_cyc;

    memset(m->ram, 0, sizeof(m->ram));
    memset(m->u4_regs, 0, sizeof(m->u4_regs));
    m->ddr1 = m->ddr2 = m->ddr3 = m->ddr4 = 0u;
    m->p1_data = m->p2_data = m->p3_data = m->p4_data = 0u;
    m->p1_out = m->p2_out = m->p3_out = m->p4_out = 0xFFu;
    m->port3_in = 0u;
    m->p3csr = 0u;
}

void bublbobl_mcu_set_reset_line(BublboblMCU *m, int asserted) {
    uint8_t st = asserted ? 1u : 0u;
    if (st && !m->reset_asserted) {
        bublbobl_mcu_reset(m);
    }
    m->reset_asserted = st;
}

void bublbobl_mcu_run_to(BublboblMCU *m, uint64_t target_cyc) {
    if (m->reset_asserted) {
        m->cpu.cycles = target_cyc;
        m->cpu.timer_last_cyc = target_cyc;
        return;
    }
    if (!m->cpu.missing_hit && m->cpu.cycles < target_cyc) {
        bublbobl_mcu_hd63701_run(&m->cpu, target_cyc);
        if (m->cpu.missing_hit) {
            m->mcu_missing++;
            fprintf(stderr, "[MCU-MISSING] Bubble Bobble MC6801U4 PC=0x%04X from 0x%04X\n",
                    (unsigned)m->cpu.missing_pc, (unsigned)m->cpu.missing_from);
            FILE *fp = fopen("faltantes_bublbobl_mcu.txt", "a");
            if (fp) {
                fprintf(fp, "0x%04X  # from 0x%04X\n",
                        (unsigned)m->cpu.missing_pc, (unsigned)m->cpu.missing_from);
                fclose(fp);
            }
        }
    }
    if (m->cpu.cycles < target_cyc) {
        m->cpu.cycles = target_cyc;
    }
    m6803_timer_sync(&m->cpu);
}

void bublbobl_mcu_save(const BublboblMCU *m, BublboblMCUSave *out) {
    memset(out, 0, sizeof(*out));
    out->a = m->cpu.a; out->b = m->cpu.b; out->cc = m->cpu.cc;
    out->wai = m->cpu.wai; out->slp = m->cpu.slp;
    out->nmi_line = m->cpu.nmi_line; out->nmi_pending = m->cpu.nmi_pending;
    out->irq_line = m->cpu.irq_line; out->cli_delay = m->cpu.cli_delay;
    out->stop = m->cpu.stop;
    out->tcsr = m->cpu.tcsr; out->pending_tcsr = m->cpu.pending_tcsr;
    out->latch09 = m->cpu.latch09;
    out->x = m->cpu.x; out->s = m->cpu.s; out->pc = m->cpu.pc;
    out->timer_cnt = m->cpu.timer_cnt; out->timer_ocr = m->cpu.timer_ocr;
    out->timer_last_cyc = m->cpu.timer_last_cyc;
    out->cycles = m->cpu.cycles;

    memcpy(out->ram, m->ram, sizeof(out->ram));
    out->ddr1 = m->ddr1; out->ddr2 = m->ddr2; out->ddr3 = m->ddr3; out->ddr4 = m->ddr4;
    out->p1_data = m->p1_data; out->p2_data = m->p2_data; out->p3_data = m->p3_data; out->p4_data = m->p4_data;
    out->p1_out = m->p1_out; out->p2_out = m->p2_out; out->p3_out = m->p3_out; out->p4_out = m->p4_out;
    out->port3_in = m->port3_in; out->p3csr = m->p3csr; out->reset_asserted = m->reset_asserted;
    memcpy(out->u4_regs, m->u4_regs, sizeof(out->u4_regs));
}

void bublbobl_mcu_restore(BublboblMCU *m, const BublboblMCUSave *in) {
    memset(&m->cpu, 0, sizeof(m->cpu));
    m->cpu.rom           = m->rom64k;
    m->cpu.ext_io_mode   = 1u;
    m->cpu.timer_enabled = 1u;
    m->cpu.ext_read      = mcu_ext_read;
    m->cpu.ext_write     = mcu_ext_write;
    m->cpu.user          = m;

    m->cpu.a = in->a; m->cpu.b = in->b; m->cpu.cc = in->cc;
    m->cpu.wai = in->wai; m->cpu.slp = in->slp;
    m->cpu.nmi_line = in->nmi_line; m->cpu.nmi_pending = in->nmi_pending;
    m->cpu.irq_line = in->irq_line; m->cpu.cli_delay = in->cli_delay;
    m->cpu.stop = in->stop;
    m->cpu.tcsr = in->tcsr; m->cpu.pending_tcsr = in->pending_tcsr;
    m->cpu.latch09 = in->latch09;
    m->cpu.x = in->x; m->cpu.s = in->s; m->cpu.pc = in->pc;
    m->cpu.timer_cnt = in->timer_cnt; m->cpu.timer_ocr = in->timer_ocr;
    m->cpu.timer_last_cyc = in->timer_last_cyc;
    m->cpu.cycles = in->cycles;

    memcpy(m->ram, in->ram, sizeof(m->ram));
    m->ddr1 = in->ddr1; m->ddr2 = in->ddr2; m->ddr3 = in->ddr3; m->ddr4 = in->ddr4;
    m->p1_data = in->p1_data; m->p2_data = in->p2_data; m->p3_data = in->p3_data; m->p4_data = in->p4_data;
    m->p1_out = in->p1_out; m->p2_out = in->p2_out; m->p3_out = in->p3_out; m->p4_out = in->p4_out;
    m->port3_in = in->port3_in; m->p3csr = in->p3csr; m->reset_asserted = in->reset_asserted;
    memcpy(m->u4_regs, in->u4_regs, sizeof(m->u4_regs));
}

#include "cpu_host.h"
#include "cpurt.h"
#include "z80_gen.h"

#include <string.h>

#define Z80_HOST_MAGIC 0x3038305Au /* "Z080" little-endian */

typedef struct {
    Z80Pair  af, bc, de, hl;
    Z80Pair  af2, bc2, de2, hl2;
    Z80Pair  ix, iy;
    uint16_t sp;
    uint16_t pc;
    uint8_t  i;
    uint8_t  r;
    uint8_t  iff1;
    uint8_t  iff2;
    uint8_t  im;
    uint8_t  halted;
    uint8_t  nmi_pending;
    uint8_t  irq_pending;
    uint16_t irq_vec;
    uint8_t  ei_delay;
    uint8_t  rom_bank;
    uint16_t bank_start;
    uint16_t bank_end;
    uint64_t cycles;
} Z80CpuState;

static Z80CPU g_cpu;
static const GameDriver *g_drv = NULL;

static void z80_host_reset(const GameDriver *drv, const DkongConfig *cfg, const char *missing_path) {
    g_drv = drv;
    drv->reset(&g_cpu, cfg, missing_path);
}

static void z80_host_run(uint64_t target_cycles) {
    if (g_drv && g_drv->run_frame_z80) {
        g_drv->run_frame_z80(&g_cpu, target_cycles);
    } else {
        game_z80_run(&g_cpu, target_cycles);
    }
}

static void z80_host_on_vblank(const GameDriver *drv) {
    drv->on_vblank(&g_cpu);
}

static void z80_host_render_frame(const GameDriver *drv) {
    drv->render_frame(&g_cpu);
}

static uint64_t z80_host_get_cycles(void) {
    return g_cpu.cycles;
}

static uint32_t z80_host_get_pc(void) {
    return Z80_DISPATCH_KEY(&g_cpu);
}

static int z80_host_get_missing(uint32_t *out_key, uint32_t *out_from) {
    if (!g_cpu.missing_hit) {
        return 0;
    }
    if (out_key)  *out_key  = g_cpu.missing_key;
    if (out_from) *out_from = g_cpu.missing_from_key;
    return 1;
}

static int z80_host_save_cpu(void *dst, size_t cap) {
    if (cap < sizeof(Z80CpuState)) {
        return 0;
    }
    Z80CpuState st;
    memset(&st, 0, sizeof(st));
    st.af          = g_cpu.af;
    st.bc          = g_cpu.bc;
    st.de          = g_cpu.de;
    st.hl          = g_cpu.hl;
    st.af2         = g_cpu.af2;
    st.bc2         = g_cpu.bc2;
    st.de2         = g_cpu.de2;
    st.hl2         = g_cpu.hl2;
    st.ix          = g_cpu.ix;
    st.iy          = g_cpu.iy;
    st.sp          = g_cpu.sp;
    st.pc          = g_cpu.pc;
    st.i           = g_cpu.i;
    st.r           = g_cpu.r;
    st.iff1        = g_cpu.iff1;
    st.iff2        = g_cpu.iff2;
    st.im          = g_cpu.im;
    st.halted      = g_cpu.halted;
    st.nmi_pending = g_cpu.nmi_pending;
    st.irq_pending = g_cpu.irq_pending;
    st.irq_vec     = g_cpu.irq_vec;
    st.ei_delay    = g_cpu.ei_delay;
    st.rom_bank    = g_cpu.rom_bank;
    st.bank_start  = g_cpu.bank_start;
    st.bank_end    = g_cpu.bank_end;
    st.cycles      = g_cpu.cycles;
    memcpy(dst, &st, sizeof(st));
    return 1;
}

static int z80_host_load_cpu(const GameDriver *drv, const DkongConfig *cfg,
                             const char *missing_path,
                             const void *cpu_src, size_t cpu_size,
                             const void *blob_src, size_t blob_size) {
    if (cpu_size != sizeof(Z80CpuState)) {
        return 0;
    }
    if (!drv->load_state(&g_cpu, cfg, missing_path, blob_src, blob_size)) {
        return 0;
    }
    g_drv = drv;
    Z80CpuState st;
    memcpy(&st, cpu_src, sizeof(st));
    g_cpu.af           = st.af;
    g_cpu.bc           = st.bc;
    g_cpu.de           = st.de;
    g_cpu.hl           = st.hl;
    g_cpu.af2          = st.af2;
    g_cpu.bc2          = st.bc2;
    g_cpu.de2          = st.de2;
    g_cpu.hl2          = st.hl2;
    g_cpu.ix           = st.ix;
    g_cpu.iy           = st.iy;
    g_cpu.sp           = st.sp;
    g_cpu.pc           = st.pc;
    g_cpu.i            = st.i;
    g_cpu.r            = st.r;
    g_cpu.iff1         = st.iff1;
    g_cpu.iff2         = st.iff2;
    g_cpu.im           = st.im;
    g_cpu.halted       = st.halted;
    g_cpu.nmi_pending  = st.nmi_pending;
    g_cpu.irq_pending  = st.irq_pending;
    g_cpu.irq_vec      = st.irq_vec ? st.irq_vec : 0x0038u;
    g_cpu.ei_delay     = st.ei_delay;
    g_cpu.rom_bank     = st.rom_bank;
    g_cpu.bank_start   = st.bank_start;
    g_cpu.bank_end     = st.bank_end;
    g_cpu.cycles       = st.cycles;
    g_cpu.missing_hit  = 0;
    g_cpu.missing_pc   = 0;
    g_cpu.missing_from = 0;
    g_cpu.missing_key  = 0u;
    g_cpu.missing_from_key = 0u;
    g_cpu.last_key     = 0u;
    g_cpu.stop         = 0;
    g_cpu.missing_path = missing_path;
    return 1;
}

static const CpuHost g_z80_host = {
    .cpu_magic      = Z80_HOST_MAGIC,
    .cpu_state_size = sizeof(Z80CpuState),
    .reset          = z80_host_reset,
    .run            = z80_host_run,
    .on_vblank      = z80_host_on_vblank,
    .render_frame   = z80_host_render_frame,
    .get_cycles     = z80_host_get_cycles,
    .get_pc         = z80_host_get_pc,
    .get_missing    = z80_host_get_missing,
    .save_cpu       = z80_host_save_cpu,
    .load_cpu       = z80_host_load_cpu,
};

const CpuHost *arcade_get_cpu_host(void) {
    return &g_z80_host;
}

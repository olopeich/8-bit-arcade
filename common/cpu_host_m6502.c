#include "cpu_host.h"
#include "m6502rt.h"
#include "m6502_gen.h"

#include <string.h>

#define M6502_HOST_MAGIC 0x32303536u /* "6502" little-endian */

typedef struct {
    uint8_t  a, x, y, sp, p;
    uint16_t pc;
    uint8_t  decimal_disabled;
    uint8_t  nmi_line;
    uint8_t  nmi_pending;
    uint8_t  irq_line;
    uint64_t cycles;
} M6502CpuState;

static M6502CPU g_cpu;
static const GameDriver *g_drv = NULL;

static void m6502_host_reset(const GameDriver *drv, const DkongConfig *cfg, const char *missing_path) {
    g_drv = drv;
    drv->reset_m6502(&g_cpu, cfg, missing_path);
}

static void m6502_host_run(uint64_t target_cycles) {
    if (g_drv && g_drv->run_frame_m6502) {
        g_drv->run_frame_m6502(&g_cpu, target_cycles);
    } else {
        game_m6502_run(&g_cpu, target_cycles);
    }
}

static void m6502_host_on_vblank(const GameDriver *drv) {
    if (drv->on_vblank_m6502) {
        drv->on_vblank_m6502(&g_cpu);
    }
}

static void m6502_host_render_frame(const GameDriver *drv) {
    drv->render_frame_m6502(&g_cpu);
}

static uint64_t m6502_host_get_cycles(void) {
    return g_cpu.cycles;
}

static uint32_t m6502_host_get_pc(void) {
    return (uint32_t)g_cpu.pc;
}

static int m6502_host_get_missing(uint32_t *out_key, uint32_t *out_from) {
    if (!g_cpu.missing_hit) {
        return 0;
    }
    if (out_key)  *out_key  = (uint32_t)g_cpu.missing_pc;
    if (out_from) *out_from = (uint32_t)g_cpu.missing_from;
    return 1;
}

static int m6502_host_save_cpu(void *dst, size_t cap) {
    if (cap < sizeof(M6502CpuState)) {
        return 0;
    }
    M6502CpuState st;
    memset(&st, 0, sizeof(st));
    st.a                = g_cpu.a;
    st.x                = g_cpu.x;
    st.y                = g_cpu.y;
    st.sp               = g_cpu.sp;
    st.p                = g_cpu.p;
    st.pc               = g_cpu.pc;
    st.decimal_disabled = g_cpu.decimal_disabled;
    st.nmi_line         = g_cpu.nmi_line;
    st.nmi_pending      = g_cpu.nmi_pending;
    st.irq_line         = g_cpu.irq_line;
    st.cycles           = g_cpu.cycles;
    memcpy(dst, &st, sizeof(st));
    return 1;
}

static int m6502_host_load_cpu(const GameDriver *drv, const DkongConfig *cfg,
                               const char *missing_path,
                               const void *cpu_src, size_t cpu_size,
                               const void *blob_src, size_t blob_size) {
    if (cpu_size != sizeof(M6502CpuState)) {
        return 0;
    }
    g_drv = drv;
    if (!drv->load_state_m6502(&g_cpu, cfg, missing_path, blob_src, blob_size)) {
        return 0;
    }
    M6502CpuState st;
    memcpy(&st, cpu_src, sizeof(st));
    g_cpu.a                = st.a;
    g_cpu.x                = st.x;
    g_cpu.y                = st.y;
    g_cpu.sp               = st.sp;
    g_cpu.p                = st.p;
    g_cpu.pc               = st.pc;
    g_cpu.decimal_disabled = st.decimal_disabled;
    g_cpu.nmi_line         = st.nmi_line;
    g_cpu.nmi_pending      = st.nmi_pending;
    g_cpu.irq_line         = st.irq_line;
    g_cpu.cycles           = st.cycles;
    g_cpu.missing_hit      = 0;
    g_cpu.missing_pc       = 0;
    g_cpu.missing_from     = 0;
    g_cpu.stop             = 0;
    g_cpu.missing_path     = missing_path;
    return 1;
}

static const CpuHost g_m6502_host = {
    .cpu_magic      = M6502_HOST_MAGIC,
    .cpu_state_size = sizeof(M6502CpuState),
    .reset          = m6502_host_reset,
    .run            = m6502_host_run,
    .on_vblank      = m6502_host_on_vblank,
    .render_frame   = m6502_host_render_frame,
    .get_cycles     = m6502_host_get_cycles,
    .get_pc         = m6502_host_get_pc,
    .get_missing    = m6502_host_get_missing,
    .save_cpu       = m6502_host_save_cpu,
    .load_cpu       = m6502_host_load_cpu,
};

const CpuHost *arcade_get_cpu_host(void) {
    return &g_m6502_host;
}

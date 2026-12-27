#include "cpu_host.h"
#include "s2650rt.h"
#include "s2650_gen.h"

#include <string.h>

#define S2650_HOST_MAGIC 0x30353632u /* "2650" little-endian */

typedef struct {
    uint8_t  r[7];
    uint16_t ras[8];
    uint16_t pc;
    uint8_t  psu;
    uint8_t  psl;
    uint8_t  halted;
    uint8_t  irq_line;
    uint64_t cycles;
} S2650CpuState;

static S2650CPU g_cpu;
static const GameDriver *g_drv = NULL;

static void s2650_host_reset(const GameDriver *drv, const DkongConfig *cfg, const char *missing_path) {
    g_drv = drv;
    drv->reset_s2650(&g_cpu, cfg, missing_path);
}

static void s2650_host_run(uint64_t target_cycles) {
    if (g_drv && g_drv->run_frame_s2650) {
        g_drv->run_frame_s2650(&g_cpu, target_cycles);
    } else {
        game_s2650_run(&g_cpu, target_cycles);
    }
}

static void s2650_host_on_vblank(const GameDriver *drv) {
    if (drv->on_vblank_s2650) {
        drv->on_vblank_s2650(&g_cpu);
    }
}

static void s2650_host_render_frame(const GameDriver *drv) {
    drv->render_frame_s2650(&g_cpu);
}

static uint64_t s2650_host_get_cycles(void) {
    return g_cpu.cycles;
}

static uint32_t s2650_host_get_pc(void) {
    return (uint32_t)g_cpu.pc;
}

static int s2650_host_get_missing(uint32_t *out_key, uint32_t *out_from) {
    if (!g_cpu.missing_hit) {
        return 0;
    }
    if (out_key)  *out_key  = (uint32_t)g_cpu.missing_pc;
    if (out_from) *out_from = (uint32_t)g_cpu.missing_from;
    return 1;
}

static int s2650_host_save_cpu(void *dst, size_t cap) {
    if (cap < sizeof(S2650CpuState)) {
        return 0;
    }
    S2650CpuState st;
    memset(&st, 0, sizeof(st));
    memcpy(st.r, g_cpu.r, sizeof(st.r));
    memcpy(st.ras, g_cpu.ras, sizeof(st.ras));
    st.pc       = g_cpu.pc;
    st.psu      = g_cpu.psu;
    st.psl      = g_cpu.psl;
    st.halted   = g_cpu.halted;
    st.irq_line = g_cpu.irq_line;
    st.cycles   = g_cpu.cycles;
    memcpy(dst, &st, sizeof(st));
    return 1;
}

static int s2650_host_load_cpu(const GameDriver *drv, const DkongConfig *cfg,
                               const char *missing_path,
                               const void *cpu_src, size_t cpu_size,
                               const void *blob_src, size_t blob_size) {
    if (cpu_size != sizeof(S2650CpuState)) {
        return 0;
    }
    g_drv = drv;
    if (!drv->load_state_s2650(&g_cpu, cfg, missing_path, blob_src, blob_size)) {
        return 0;
    }
    S2650CpuState st;
    memcpy(&st, cpu_src, sizeof(st));
    memcpy(g_cpu.r, st.r, sizeof(g_cpu.r));
    memcpy(g_cpu.ras, st.ras, sizeof(g_cpu.ras));
    g_cpu.pc           = st.pc;
    g_cpu.psu          = st.psu;
    g_cpu.psl          = st.psl;
    g_cpu.halted       = st.halted;
    g_cpu.irq_line     = st.irq_line;
    g_cpu.cycles       = st.cycles;
    g_cpu.missing_hit  = 0;
    g_cpu.missing_pc   = 0;
    g_cpu.missing_from = 0;
    g_cpu.stop         = 0;
    g_cpu.missing_path = missing_path;
    return 1;
}

static const CpuHost g_s2650_host = {
    .cpu_magic      = S2650_HOST_MAGIC,
    .cpu_state_size = sizeof(S2650CpuState),
    .reset          = s2650_host_reset,
    .run            = s2650_host_run,
    .on_vblank      = s2650_host_on_vblank,
    .render_frame   = s2650_host_render_frame,
    .get_cycles     = s2650_host_get_cycles,
    .get_pc         = s2650_host_get_pc,
    .get_missing    = s2650_host_get_missing,
    .save_cpu       = s2650_host_save_cpu,
    .load_cpu       = s2650_host_load_cpu,
};

const CpuHost *arcade_get_cpu_host(void) {
    return &g_s2650_host;
}

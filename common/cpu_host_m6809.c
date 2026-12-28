#include "cpu_host.h"
#include "m6809rt.h"
#include "m6809_gen.h"

#include <string.h>

#define M6809_HOST_MAGIC 0x39303836u /* "6809" little-endian */

typedef struct {
    M6809Pair d;
    uint16_t  x, y, u, s, pc;
    uint8_t   dp, cc;
    uint8_t   irq_line;
    uint8_t   irq_hold;
    uint8_t   firq_line;
    uint8_t   firq_hold;
    uint8_t   nmi_line;
    uint8_t   nmi_asserted;
    uint8_t   lds_encountered;
    uint8_t   sync_wait;
    uint8_t   cwai_wait;
    uint8_t   rom_bank;
    uint64_t  cycles;
} M6809CpuState;

static M6809CPU g_cpu;
static const GameDriver *g_drv = NULL;

static void m6809_host_reset(const GameDriver *drv, const DkongConfig *cfg, const char *missing_path) {
    g_drv = drv;
    drv->reset_m6809(&g_cpu, cfg, missing_path);
}

static void m6809_host_run(uint64_t target_cycles) {
    if (g_drv && g_drv->run_frame_m6809) {
        g_drv->run_frame_m6809(&g_cpu, target_cycles);
    } else {
        game_m6809_run(&g_cpu, target_cycles);
    }
}

static void m6809_host_on_vblank(const GameDriver *drv) {
    drv->on_vblank_m6809(&g_cpu);
}

static void m6809_host_render_frame(const GameDriver *drv) {
    drv->render_frame_m6809(&g_cpu);
}

static uint64_t m6809_host_get_cycles(void) {
    return g_cpu.cycles;
}

static uint32_t m6809_host_get_pc(void) {
    return M6809_DISPATCH_KEY(&g_cpu);
}

static int m6809_host_get_missing(uint32_t *out_key, uint32_t *out_from) {
    if (!g_cpu.missing_hit) {
        return 0;
    }
    if (out_key)  *out_key  = g_cpu.missing_key;
    if (out_from) *out_from = g_cpu.missing_from;
    return 1;
}

static int m6809_host_save_cpu(void *dst, size_t cap) {
    if (cap < sizeof(M6809CpuState)) {
        return 0;
    }
    M6809CpuState st;
    memset(&st, 0, sizeof(st));
    st.d               = g_cpu.d;
    st.x               = g_cpu.x;
    st.y               = g_cpu.y;
    st.u               = g_cpu.u;
    st.s               = g_cpu.s;
    st.pc              = g_cpu.pc;
    st.dp              = g_cpu.dp;
    st.cc              = g_cpu.cc;
    st.irq_line        = g_cpu.irq_line;
    st.irq_hold        = g_cpu.irq_hold;
    st.firq_line       = g_cpu.firq_line;
    st.firq_hold       = g_cpu.firq_hold;
    st.nmi_line        = g_cpu.nmi_line;
    st.nmi_asserted    = g_cpu.nmi_asserted;
    st.lds_encountered = g_cpu.lds_encountered;
    st.sync_wait       = g_cpu.sync_wait;
    st.cwai_wait       = g_cpu.cwai_wait;
    st.rom_bank        = g_cpu.rom_bank;
    st.cycles          = g_cpu.cycles;
    memcpy(dst, &st, sizeof(st));
    return 1;
}

static int m6809_host_load_cpu(const GameDriver *drv, const DkongConfig *cfg,
                               const char *missing_path,
                               const void *cpu_src, size_t cpu_size,
                               const void *blob_src, size_t blob_size) {
    if (cpu_size != sizeof(M6809CpuState)) {
        return 0;
    }
    M6809CpuState st;
    memcpy(&st, cpu_src, sizeof(st));
    g_drv = drv;
    g_cpu.rom_bank = st.rom_bank;
    if (!drv->load_state_m6809(&g_cpu, cfg, missing_path, blob_src, blob_size)) {
        return 0;
    }
    g_cpu.d               = st.d;
    g_cpu.x               = st.x;
    g_cpu.y               = st.y;
    g_cpu.u               = st.u;
    g_cpu.s               = st.s;
    g_cpu.pc              = st.pc;
    g_cpu.dp              = st.dp;
    g_cpu.cc              = st.cc;
    g_cpu.irq_line        = st.irq_line;
    g_cpu.irq_hold        = st.irq_hold;
    g_cpu.firq_line       = st.firq_line;
    g_cpu.firq_hold       = st.firq_hold;
    g_cpu.nmi_line        = st.nmi_line;
    g_cpu.nmi_asserted    = st.nmi_asserted;
    g_cpu.lds_encountered = st.lds_encountered;
    g_cpu.sync_wait       = st.sync_wait;
    g_cpu.cwai_wait       = st.cwai_wait;
    g_cpu.rom_bank        = st.rom_bank;
    g_cpu.cycles          = st.cycles;
    g_cpu.missing_hit     = 0;
    g_cpu.missing_key     = 0;
    g_cpu.missing_from    = 0;
    g_cpu.stop            = 0;
    g_cpu.missing_path    = missing_path;
    return 1;
}

static const CpuHost g_m6809_host = {
    .cpu_magic      = M6809_HOST_MAGIC,
    .cpu_state_size = sizeof(M6809CpuState),
    .reset          = m6809_host_reset,
    .run            = m6809_host_run,
    .on_vblank      = m6809_host_on_vblank,
    .render_frame   = m6809_host_render_frame,
    .get_cycles     = m6809_host_get_cycles,
    .get_pc         = m6809_host_get_pc,
    .get_missing    = m6809_host_get_missing,
    .save_cpu       = m6809_host_save_cpu,
    .load_cpu       = m6809_host_load_cpu,
};

const CpuHost *arcade_get_cpu_host(void) {
    return &g_m6809_host;
}

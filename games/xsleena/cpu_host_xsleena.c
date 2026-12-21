#include "cpu_host.h"
#include "hw.h"
#include "m6809rt.h"
#include "m6809_gen.h"
#include "m6809_sub_gen.h"

#include <string.h>

#define XSLEENA_DUAL_MAGIC 0x44393039u /* "909D" little-endian */
#define XSLEENA_SCANLINES  272
#define XSLEENA_SL_CYCLES  96u

typedef struct {
    M6809Pair d;
    uint16_t  x, y, u, s, pc;
    uint8_t   dp, cc;
    uint8_t   irq_line;
    uint8_t   irq_hold;
    uint8_t   firq_line;
    uint8_t   nmi_line;
    uint8_t   nmi_asserted;
    uint8_t   lds_encountered;
    uint8_t   sync_wait;
    uint8_t   cwai_wait;
    uint8_t   rom_bank;
    uint64_t  cycles;
} M6809CpuRegState;

typedef struct {
    M6809CpuRegState a;
    M6809CpuRegState b;
    int              scanline;
    uint64_t         sl_base_cyc;
    uint8_t          sl_started;
    uint8_t          overclock;
} XsleenaDualCpuState;

static M6809CPU g_cpu_a;
static M6809CPU g_cpu_b;
static int      g_scanline = 0;
static uint64_t g_sl_base_cyc = 0u;
static uint8_t  g_sl_started = 0u;
static uint8_t  g_frame_rendered = 0u;
static uint8_t  g_overclock = 1u;

static void save_regs(const M6809CPU *c, M6809CpuRegState *st) {
    memset(st, 0, sizeof(*st));
    st->d               = c->d;
    st->x               = c->x;
    st->y               = c->y;
    st->u               = c->u;
    st->s               = c->s;
    st->pc              = c->pc;
    st->dp              = c->dp;
    st->cc              = c->cc;
    st->irq_line        = c->irq_line;
    st->irq_hold        = c->irq_hold;
    st->firq_line       = c->firq_line;
    st->nmi_line        = c->nmi_line;
    st->nmi_asserted    = c->nmi_asserted;
    st->lds_encountered = c->lds_encountered;
    st->sync_wait       = c->sync_wait;
    st->cwai_wait       = c->cwai_wait;
    st->rom_bank        = c->rom_bank;
    st->cycles          = c->cycles;
}

static void load_regs(M6809CPU *c, const M6809CpuRegState *st, const char *missing_path) {
    c->d               = st->d;
    c->x               = st->x;
    c->y               = st->y;
    c->u               = st->u;
    c->s               = st->s;
    c->pc              = st->pc;
    c->dp              = st->dp;
    c->cc              = st->cc;
    c->irq_line        = st->irq_line;
    c->irq_hold        = st->irq_hold;
    c->firq_line       = st->firq_line;
    c->nmi_line        = st->nmi_line;
    c->nmi_asserted    = st->nmi_asserted;
    c->lds_encountered = st->lds_encountered;
    c->sync_wait       = st->sync_wait;
    c->cwai_wait       = st->cwai_wait;
    c->rom_bank        = st->rom_bank;
    c->cycles          = st->cycles;
    c->missing_hit     = 0;
    c->missing_key     = 0u;
    c->missing_from    = 0u;
    c->stop            = 0;
    c->missing_path    = missing_path;
}

static void dual_host_reset(const GameDriver *drv, const DkongConfig *cfg, const char *missing_path) {
    (void)drv;
    xsleena_reset_dual(&g_cpu_a, &g_cpu_b, cfg, missing_path);
    g_scanline       = 0;
    g_sl_base_cyc    = 0u;
    g_sl_started     = 0u;
    g_frame_rendered = 0u;
    g_overclock      = (uint8_t)xsleena_get_overclock();
}

static void dual_host_run(uint64_t target_cycles) {
    uint64_t oc = (uint64_t)((g_overclock >= 1u && g_overclock <= 4u) ? g_overclock : 1u);
    uint64_t target_real = target_cycles * oc;
    uint64_t sl_cycles = XSLEENA_SL_CYCLES * oc;

    while (g_cpu_a.cycles < target_real && !g_cpu_a.stop && !g_cpu_b.stop) {
        if (!g_sl_started) {
            xsleena_on_scanline_start(&g_cpu_a, g_scanline);
            g_sl_started = 1u;
            if (g_scanline == 248) {
                g_frame_rendered = 1u;
            }
        }

        uint64_t sl_end = g_sl_base_cyc + sl_cycles;
        uint64_t run_to = (sl_end < target_real) ? sl_end : target_real;

        game_m6809_run(&g_cpu_a, run_to);
        if (g_cpu_a.missing_hit || g_cpu_a.stop) {
            break;
        }
        game_m6809_sub_run(&g_cpu_b, g_cpu_a.cycles);
        if (g_cpu_b.missing_hit || g_cpu_b.stop) {
            break;
        }
        xsleena_step_mcu(g_cpu_a.cycles);

        if (g_cpu_a.cycles >= sl_end) {
            g_sl_base_cyc = sl_end;
            g_scanline++;
            if (g_scanline >= XSLEENA_SCANLINES) {
                g_scanline = 0;
            }
            g_sl_started = 0u;
        }
    }
}

static void dual_host_on_vblank(const GameDriver *drv) {
    (void)drv;
    /* NMI, FIRQ, and VBLANK are already fired at exact scanlines in dual_host_run(). */
}

static void dual_host_render_frame(const GameDriver *drv) {
    (void)drv;
    if (!g_frame_rendered) {
        xsleena_render_full_snapshot(&g_cpu_a);
    } else {
        g_frame_rendered = 0u;
    }
}

static uint64_t dual_host_get_cycles(void) {
    uint64_t oc = (uint64_t)((g_overclock >= 1u && g_overclock <= 4u) ? g_overclock : 1u);
    return g_cpu_a.cycles / oc;
}

static uint32_t dual_host_get_pc(void) {
    return M6809_DISPATCH_KEY(&g_cpu_a);
}

static int dual_host_get_missing(uint32_t *out_key, uint32_t *out_from) {
    if (g_cpu_a.missing_hit) {
        if (out_key)  *out_key  = g_cpu_a.missing_key;
        if (out_from) *out_from = g_cpu_a.missing_from;
        return 1;
    }
    if (g_cpu_b.missing_hit) {
        if (out_key)  *out_key  = g_cpu_b.missing_key;
        if (out_from) *out_from = g_cpu_b.missing_from;
        return 1;
    }
    return 0;
}

static int dual_host_save_cpu(void *dst, size_t cap) {
    if (cap < sizeof(XsleenaDualCpuState)) {
        return 0;
    }
    XsleenaDualCpuState st;
    memset(&st, 0, sizeof(st));
    save_regs(&g_cpu_a, &st.a);
    save_regs(&g_cpu_b, &st.b);
    st.scanline    = g_scanline;
    st.sl_base_cyc = g_sl_base_cyc;
    st.sl_started  = g_sl_started;
    st.overclock   = g_overclock;
    memcpy(dst, &st, sizeof(st));
    return 1;
}

static int dual_host_load_cpu(const GameDriver *drv, const DkongConfig *cfg,
                              const char *missing_path,
                              const void *cpu_src, size_t cpu_size,
                              const void *blob_src, size_t blob_size) {
    if (cpu_size != sizeof(XsleenaDualCpuState)) {
        return 0;
    }
    if (!drv->load_state_m6809(&g_cpu_a, cfg, missing_path, blob_src, blob_size)) {
        return 0;
    }
    XsleenaDualCpuState st;
    memcpy(&st, cpu_src, sizeof(st));
    load_regs(&g_cpu_a, &st.a, missing_path);
    load_regs(&g_cpu_b, &st.b, "faltantes_xsleena_sub.txt");
    g_scanline       = st.scanline;
    g_sl_base_cyc    = st.sl_base_cyc;
    g_sl_started     = st.sl_started;
    g_overclock      = (st.overclock >= 1u && st.overclock <= 4u) ? st.overclock : 1u;
    g_frame_rendered = 0u;
    xsleena_set_overclock(g_overclock);
    xsleena_sync_banks_after_load(&g_cpu_a, &g_cpu_b);
    xsleena_render_full_snapshot(&g_cpu_a);
    return 1;
}

static const CpuHost g_xsleena_dual_host = {
    .cpu_magic      = XSLEENA_DUAL_MAGIC,
    .cpu_state_size = sizeof(XsleenaDualCpuState),
    .reset          = dual_host_reset,
    .run            = dual_host_run,
    .on_vblank      = dual_host_on_vblank,
    .render_frame   = dual_host_render_frame,
    .get_cycles     = dual_host_get_cycles,
    .get_pc         = dual_host_get_pc,
    .get_missing    = dual_host_get_missing,
    .save_cpu       = dual_host_save_cpu,
    .load_cpu       = dual_host_load_cpu,
};

const CpuHost *arcade_get_cpu_host(void) {
    return &g_xsleena_dual_host;
}

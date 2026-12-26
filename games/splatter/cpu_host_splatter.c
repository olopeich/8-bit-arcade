#include "cpu_host.h"
#include "hw.h"
#include "m6803rt.h"
#include "m6809rt.h"
#include "m6809_gen.h"
#include "m6809_sub_gen.h"
#include "m6809_sound_gen.h"
#include "m6803_mcu_gen.h"

#include <stdio.h>
#include <string.h>

#define SPLATTER_HOST_MAGIC 0x31534E34u /* "4NS1" little-endian */
#define SPLATTER_SLICE_CYC  32u
#define SPLATTER_VBL_FALL   3840u /* 40 scanlines x 96 cycles/scanline */
#define SPLATTER_FRAME_CYC  25344u

extern SplatterHW *splatter_get_hw(void);
extern void splatter_get_cpu_debug(uint8_t *out_subres, uint32_t *out_main_pc,
                                   uint32_t *out_sub_pc, uint32_t *out_snd_pc,
                                   uint16_t *out_mcu_pc);

typedef struct {
    M6809Pair d;
    uint16_t  x, y, u, s, pc;
    uint8_t   dp, cc;
    uint8_t   irq_line, irq_hold;
    uint8_t   firq_line, firq_hold;
    uint8_t   nmi_line, nmi_asserted;
    uint8_t   lds_encountered, sync_wait, cwai_wait;
    uint8_t   rom_bank;
    uint64_t  cycles;
} M6809RegState;

typedef struct {
    uint8_t  a, b, cc;
    uint16_t x, s, pc;
    uint8_t  wai, slp, nmi_line, nmi_pending, irq_line, cli_delay, stop;
    uint8_t  timer_enabled, tcsr, pending_tcsr, latch09;
    uint16_t timer_cnt, timer_ocr;
    uint64_t timer_last_cyc;
    uint64_t cycles;
    uint8_t  ram[128];
    uint8_t  p1_ddr, p2_ddr, p1_data, p2_data, p2_written;
} M6803RegState;

typedef struct {
    M6809RegState main_cpu;
    M6809RegState sub_cpu;
    M6809RegState audio_cpu;
    M6803RegState mcu_cpu;
    uint32_t      frame_cyc_in_frame;
    uint64_t      frame_index;
    uint8_t       vbl_fall_fired;
} SplatterCpuSave;

static M6809CPU g_main;
static M6809CPU g_sub;
static M6809CPU g_audio;
static M6803CPU g_mcu;
static uint32_t g_frame_cyc_in_frame = 0u;
static uint64_t g_frame_index = 0u;
static uint8_t  g_vbl_fall_fired = 0u;
static uint8_t  g_mcu_missing_logged = 0u;

void splatter_get_cpu_debug(uint8_t *out_subres, uint32_t *out_main_pc,
                            uint32_t *out_sub_pc, uint32_t *out_snd_pc,
                            uint16_t *out_mcu_pc) {
    SplatterHW *hw = splatter_get_hw();
    if (out_subres)  *out_subres  = hw ? hw->subres : 0u;
    if (out_main_pc) *out_main_pc = M6809_DISPATCH_KEY(&g_main);
    if (out_sub_pc)  *out_sub_pc  = M6809_DISPATCH_KEY(&g_sub);
    if (out_snd_pc)  *out_snd_pc  = M6809_DISPATCH_KEY(&g_audio);
    if (out_mcu_pc)  *out_mcu_pc  = g_mcu.pc;
}

static void save_6809(const M6809CPU *c, M6809RegState *st) {
    memset(st, 0, sizeof(*st));
    st->d = c->d;
    st->x = c->x; st->y = c->y; st->u = c->u; st->s = c->s; st->pc = c->pc;
    st->dp = c->dp; st->cc = c->cc;
    st->irq_line = c->irq_line; st->irq_hold = c->irq_hold;
    st->firq_line = c->firq_line; st->firq_hold = c->firq_hold;
    st->nmi_line = c->nmi_line; st->nmi_asserted = c->nmi_asserted;
    st->lds_encountered = c->lds_encountered;
    st->sync_wait = c->sync_wait; st->cwai_wait = c->cwai_wait;
    st->rom_bank = c->rom_bank;
    st->cycles = c->cycles;
}

static void load_6809(M6809CPU *c, const M6809RegState *st) {
    c->d = st->d;
    c->x = st->x; c->y = st->y; c->u = st->u; c->s = st->s; c->pc = st->pc;
    c->dp = st->dp; c->cc = st->cc;
    c->irq_line = st->irq_line; c->irq_hold = st->irq_hold;
    c->firq_line = st->firq_line; c->firq_hold = st->firq_hold;
    c->nmi_line = st->nmi_line; c->nmi_asserted = st->nmi_asserted;
    c->lds_encountered = st->lds_encountered;
    c->sync_wait = st->sync_wait; c->cwai_wait = st->cwai_wait;
    c->rom_bank = st->rom_bank;
    c->cycles = st->cycles;
    c->stop = 0; c->missing_hit = 0; c->missing_key = 0u; c->missing_from = 0u;
}

static void save_6803(const M6803CPU *c, M6803RegState *st) {
    memset(st, 0, sizeof(*st));
    st->a = c->a; st->b = c->b; st->cc = c->cc;
    st->x = c->x; st->s = c->s; st->pc = c->pc;
    st->wai = c->wai; st->slp = c->slp;
    st->nmi_line = c->nmi_line; st->nmi_pending = c->nmi_pending;
    st->irq_line = c->irq_line; st->cli_delay = c->cli_delay; st->stop = c->stop;
    st->timer_enabled = c->timer_enabled;
    st->tcsr = c->tcsr; st->pending_tcsr = c->pending_tcsr; st->latch09 = c->latch09;
    st->timer_cnt = c->timer_cnt; st->timer_ocr = c->timer_ocr;
    st->timer_last_cyc = c->timer_last_cyc;
    st->cycles = c->cycles;
    memcpy(st->ram, c->ram, sizeof(st->ram));
    st->p1_ddr = c->p1_ddr; st->p2_ddr = c->p2_ddr;
    st->p1_data = c->p1_data; st->p2_data = c->p2_data;
    st->p2_written = c->p2_written;
}

static void load_6803(M6803CPU *c, const M6803RegState *st) {
    c->a = st->a; c->b = st->b; c->cc = st->cc;
    c->x = st->x; c->s = st->s; c->pc = st->pc;
    c->wai = st->wai; c->slp = st->slp;
    c->nmi_line = st->nmi_line; c->nmi_pending = st->nmi_pending;
    c->irq_line = st->irq_line; c->cli_delay = st->cli_delay; c->stop = 0;
    c->timer_enabled = st->timer_enabled;
    c->tcsr = st->tcsr; c->pending_tcsr = st->pending_tcsr; c->latch09 = st->latch09;
    c->timer_cnt = st->timer_cnt; c->timer_ocr = st->timer_ocr;
    c->timer_last_cyc = st->timer_last_cyc;
    c->cycles = st->cycles;
    memcpy(c->ram, st->ram, sizeof(c->ram));
    c->p1_ddr = st->p1_ddr; c->p2_ddr = st->p2_ddr;
    c->p1_data = st->p1_data; c->p2_data = st->p2_data;
    c->p2_written = st->p2_written;
    c->missing_hit = 0; c->missing_pc = 0u; c->missing_from = 0u;
}

static void wire_cpus(SplatterHW *hw, const char *missing_path) {
    memset(&g_main,  0, sizeof(g_main));
    memset(&g_sub,   0, sizeof(g_sub));
    memset(&g_audio, 0, sizeof(g_audio));
    memset(&g_mcu,   0, sizeof(g_mcu));

    g_main.hw_ctx = hw;
    g_main.hw_read = splatter_main_r;
    g_main.hw_write = splatter_main_w;
    g_main.dispatch_key_cb = splatter_c117_dispatch_key_main;
    g_main.missing_path = missing_path;
    m6809_map_pages(&g_main, 0x00, 0xFF, M6809_PAGE_HW, M6809_PAGE_HW);

    g_sub.hw_ctx = hw;
    g_sub.hw_read = splatter_sub_r;
    g_sub.hw_write = splatter_sub_w;
    g_sub.dispatch_key_cb = splatter_c117_dispatch_key_sub;
    g_sub.missing_path = "faltantes_splatter_sub.txt";
    m6809_map_pages(&g_sub, 0x00, 0xFF, M6809_PAGE_HW, M6809_PAGE_HW);

    g_audio.hw_ctx = hw;
    g_audio.hw_read = splatter_audio_cpu_r;
    g_audio.hw_write = splatter_audio_cpu_w;
    g_audio.missing_path = "faltantes_splatter_snd.txt";
    m6809_map_pages(&g_audio, 0x00, 0xFF, M6809_PAGE_HW, M6809_PAGE_HW);

    g_mcu.user = hw;
    g_mcu.ext_io_mode = 0u;
    g_mcu.timer_enabled = 1u;
    g_mcu.ext_read = splatter_mcu_r;
    g_mcu.ext_write = splatter_mcu_w;
    g_mcu.p1_in = splatter_mcu_p1_in;
    g_mcu.p1_out = splatter_mcu_p1_out;
    g_mcu.p2_out = splatter_mcu_p2_out;

    splatter_hw_attach_cpus(hw, &g_main, &g_sub, &g_audio, &g_mcu);
}

static void log_mcu_missing_once(void) {
    if (g_mcu_missing_logged) {
        return;
    }
    g_mcu_missing_logged = 1u;
    FILE *fp = fopen("faltantes_splatter_mcu.txt", "a");
    if (fp) {
        fprintf(fp, "0x%04X  # jump from 0x%04X\n",
                (unsigned)g_mcu.missing_pc, (unsigned)g_mcu.missing_from);
        fclose(fp);
    }
}

static void splatter_host_reset(const GameDriver *drv, const DkongConfig *cfg, const char *missing_path) {
    SplatterHW *hw = splatter_get_hw();
    wire_cpus(hw, missing_path);
    drv->reset(NULL, cfg, missing_path);
    m6809_reset(&g_main);
    m6809_reset(&g_sub);
    m6809_reset(&g_audio);
    m6803_reset(&g_mcu);
    g_mcu.timer_enabled = 1u;
    g_mcu.timer_last_cyc = 0u;

    g_frame_cyc_in_frame = 0u;
    g_frame_index = 0u;
    g_vbl_fall_fired = 0u;
    g_mcu_missing_logged = 0u;
}

static void splatter_host_run(uint64_t target_cycles) {
    SplatterHW *hw = splatter_get_hw();

    while (g_main.cycles < target_cycles && !g_main.stop) {
        uint64_t rem = target_cycles - g_main.cycles;
        uint64_t step = (rem < SPLATTER_SLICE_CYC) ? rem : SPLATTER_SLICE_CYC;
        uint64_t slice_end = g_main.cycles + step;

        if (!g_vbl_fall_fired && g_frame_index > 0u && g_frame_cyc_in_frame >= SPLATTER_VBL_FALL) {
            g_vbl_fall_fired = 1u;
            if (hw->subres) {
                m6809_set_irq(&g_audio, 1);
                m6803_set_irq(&g_mcu, 1);
            }
        }

        game_m6809_run(&g_main, slice_end);
        if (g_main.missing_hit || g_main.stop) {
            break;
        }

        if (hw->subres) {
            uint64_t sync_to = g_main.cycles;
            game_m6809_sub_run(&g_sub, sync_to);
            if (g_sub.missing_hit) {
                break;
            }
            splatter_sound_m6809_run(&g_audio, sync_to);
            if (g_audio.missing_hit) {
                break;
            }
            splatter_mcu_hd63701_run(&g_mcu, sync_to);
            if (g_mcu.missing_hit) {
                log_mcu_missing_once();
                break;
            }
            splatter_audio_catchup(hw->audio, sync_to);
        }

        g_frame_cyc_in_frame += (uint32_t)step;
    }
}

static void splatter_host_on_vblank(const GameDriver *drv) {
    SplatterHW *hw = splatter_get_hw();
    if (drv->on_vblank) {
        drv->on_vblank(NULL);
    } else {
        splatter_video_copy_sprites(hw->video);
    }
    m6809_set_irq(&g_main, 1);
    if (hw->subres) {
        m6809_set_irq(&g_sub, 1);
    }
    g_frame_cyc_in_frame = 0u;
    g_vbl_fall_fired = 0u;
    g_frame_index++;
}

static void splatter_host_render_frame(const GameDriver *drv) {
    if (drv->render_frame) {
        drv->render_frame(NULL);
    }
}

static uint64_t splatter_host_get_cycles(void) {
    return g_main.cycles;
}

static uint32_t splatter_host_get_pc(void) {
    return M6809_DISPATCH_KEY(&g_main);
}

static int splatter_host_get_missing(uint32_t *out_key, uint32_t *out_from) {
    if (g_main.missing_hit) {
        printf("[MISSING CPU=MAIN] key=0x%06X from=0x%06X\n",
               (unsigned)g_main.missing_key, (unsigned)g_main.missing_from);
        if (out_key)  *out_key  = g_main.missing_key;
        if (out_from) *out_from = g_main.missing_from;
        return 1;
    }
    if (g_sub.missing_hit) {
        printf("[MISSING CPU=SUB] key=0x%06X from=0x%06X\n",
               (unsigned)g_sub.missing_key, (unsigned)g_sub.missing_from);
        if (out_key)  *out_key  = g_sub.missing_key;
        if (out_from) *out_from = g_sub.missing_from;
        return 1;
    }
    if (g_audio.missing_hit) {
        printf("[MISSING CPU=SOUND] key=0x%06X from=0x%06X\n",
               (unsigned)g_audio.missing_key, (unsigned)g_audio.missing_from);
        if (out_key)  *out_key  = g_audio.missing_key;
        if (out_from) *out_from = g_audio.missing_from;
        return 1;
    }
    if (g_mcu.missing_hit) {
        printf("[MISSING CPU=MCU] pc=0x%04X from=0x%04X\n",
               (unsigned)g_mcu.missing_pc, (unsigned)g_mcu.missing_from);
        if (out_key)  *out_key  = (uint32_t)g_mcu.missing_pc;
        if (out_from) *out_from = (uint32_t)g_mcu.missing_from;
        return 1;
    }
    return 0;
}

static int splatter_host_save_cpu(void *dst, size_t cap) {
    if (cap < sizeof(SplatterCpuSave)) {
        return 0;
    }
    SplatterCpuSave st;
    memset(&st, 0, sizeof(st));
    save_6809(&g_main, &st.main_cpu);
    save_6809(&g_sub, &st.sub_cpu);
    save_6809(&g_audio, &st.audio_cpu);
    save_6803(&g_mcu, &st.mcu_cpu);
    st.frame_cyc_in_frame = g_frame_cyc_in_frame;
    st.frame_index = g_frame_index;
    st.vbl_fall_fired = g_vbl_fall_fired;
    memcpy(dst, &st, sizeof(st));
    return 1;
}

static int splatter_host_load_cpu(const GameDriver *drv, const DkongConfig *cfg,
                                  const char *missing_path,
                                  const void *cpu_src, size_t cpu_size,
                                  const void *blob_src, size_t blob_size) {
    if (cpu_size != sizeof(SplatterCpuSave)) {
        return 0;
    }
    SplatterHW *hw = splatter_get_hw();
    wire_cpus(hw, missing_path);
    if (!drv->load_state(NULL, cfg, missing_path, blob_src, blob_size)) {
        return 0;
    }
    SplatterCpuSave st;
    memcpy(&st, cpu_src, sizeof(st));
    load_6809(&g_main, &st.main_cpu);
    load_6809(&g_sub, &st.sub_cpu);
    load_6809(&g_audio, &st.audio_cpu);
    load_6803(&g_mcu, &st.mcu_cpu);
    g_frame_cyc_in_frame = st.frame_cyc_in_frame;
    g_frame_index = st.frame_index;
    g_vbl_fall_fired = st.vbl_fall_fired;
    g_mcu_missing_logged = 0u;
    splatter_video_render(hw->video);
    return 1;
}

static const CpuHost g_splatter_cpu_host = {
    .cpu_magic      = SPLATTER_HOST_MAGIC,
    .cpu_state_size = sizeof(SplatterCpuSave),
    .reset          = splatter_host_reset,
    .run            = splatter_host_run,
    .on_vblank      = splatter_host_on_vblank,
    .render_frame   = splatter_host_render_frame,
    .get_cycles     = splatter_host_get_cycles,
    .get_pc         = splatter_host_get_pc,
    .get_missing    = splatter_host_get_missing,
    .save_cpu       = splatter_host_save_cpu,
    .load_cpu       = splatter_host_load_cpu,
};

const CpuHost *arcade_get_cpu_host(void) {
    return &g_splatter_cpu_host;
}

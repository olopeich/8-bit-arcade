#ifndef ARCADE_CPU_HOST_H
#define ARCADE_CPU_HOST_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "game_api.h"

#ifdef __cplusplus
extern "C" {
#endif

/* CPU-agnostic host interface selected at link time (cpu_host_z80.c or cpu_host_m6809.c) */
typedef struct CpuHost {
    uint32_t cpu_magic;
    size_t   cpu_state_size;

    void     (*reset)(const GameDriver *drv, const DkongConfig *cfg, const char *missing_path);
    void     (*run)(uint64_t target_cycles);
    void     (*on_vblank)(const GameDriver *drv);
    void     (*render_frame)(const GameDriver *drv);

    uint64_t (*get_cycles)(void);
    uint32_t (*get_pc)(void);
    int      (*get_missing)(uint32_t *out_key, uint32_t *out_from);

    int      (*save_cpu)(void *dst, size_t cap);
    int      (*load_cpu)(const GameDriver *drv, const DkongConfig *cfg,
                         const char *missing_path,
                         const void *cpu_src, size_t cpu_size,
                         const void *blob_src, size_t blob_size);
} CpuHost;

const CpuHost *arcade_get_cpu_host(void);

#ifdef __cplusplus
}
#endif

#endif /* ARCADE_CPU_HOST_H */

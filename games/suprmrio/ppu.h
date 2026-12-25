#ifndef SUPRMRIO_PPU_H
#define SUPRMRIO_PPU_H

#include <stdint.h>
#include "m6502rt.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SUPRMRIO_FB_W 256
#define SUPRMRIO_FB_H 240

typedef struct {
    uint8_t  ctrl;         /* $2000 */
    uint8_t  mask;         /* $2001 */
    uint8_t  status;       /* $2002 */
    uint8_t  oam_addr;     /* $2003 */
    uint8_t  fine_x;       /* 3-bit fine X scroll */
    uint8_t  write_toggle; /* $2005/$2006 shared latch */
    uint8_t  read_buf;     /* $2007 internal read buffer */
    uint8_t  io_latch;     /* Last value written/read on PPU bus */
    uint8_t  chr_bank;     /* VS. System CHR bank ($4016 bit 2) */
    uint16_t v;            /* Current VRAM address (15-bit Loopy v) */
    uint16_t t;            /* Temporary VRAM address (15-bit Loopy t) */
    uint8_t  nt_ram[0x1000]; /* 4 KB 4-screen nametable RAM */
    uint8_t  pal_ram[0x20];  /* 32-byte palette RAM */
    uint8_t  oam[0x100];     /* 256-byte sprite OAM */
} SuprmrioPPUState;

typedef struct {
    SuprmrioPPUState st;
    uint8_t  chr_rom[0x4000]; /* 2b @ 0x0000, 2a @ 0x2000 */
    uint32_t fb[SUPRMRIO_FB_W * SUPRMRIO_FB_H];
    uint64_t nmi_count;
    uint64_t sprite0_hits;
} SuprmrioPPU;

int     suprmrio_ppu_load_roms(SuprmrioPPU *p, const char *rom_dir);
void    suprmrio_ppu_reset(SuprmrioPPU *p);
uint8_t suprmrio_ppu_read(SuprmrioPPU *p, uint16_t addr);
void    suprmrio_ppu_write(SuprmrioPPU *p, M6502CPU *cpu, uint16_t addr, uint8_t val);
void    suprmrio_ppu_oam_dma(SuprmrioPPU *p, M6502CPU *cpu, uint8_t page);
void    suprmrio_ppu_render_scanline(SuprmrioPPU *p, int y);
int     suprmrio_ppu_save_ppm(const SuprmrioPPU *p, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* SUPRMRIO_PPU_H */

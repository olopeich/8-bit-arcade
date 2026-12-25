#include "ppu.h"

#include <stdio.h>
#include <string.h>

/* Exact 64-entry Ricoh RP2C04-0004 3-bit RGB palette (MAME rp2c04-0004.pal / Kevtris). */
static const uint8_t s_rp2c04_0004[64][3] = {
    /* 0x00..0x0F */
    {4,3,0}, {3,2,6}, {0,4,4}, {6,6,0}, {0,0,0}, {7,5,5}, {0,1,4}, {6,3,0},
    {5,5,5}, {3,1,0}, {0,7,0}, {0,0,3}, {7,6,4}, {7,7,0}, {0,4,0}, {5,7,2},
    /* 0x10..0x1F */
    {7,3,7}, {2,0,0}, {0,2,7}, {7,4,7}, {0,0,0}, {2,2,2}, {5,1,0}, {7,4,0},
    {6,5,3}, {0,5,3}, {4,4,7}, {1,4,0}, {4,0,3}, {0,0,0}, {4,7,3}, {3,5,7},
    /* 0x20..0x2F */
    {5,0,3}, {0,3,1}, {4,2,0}, {0,0,6}, {4,0,7}, {5,0,7}, {3,3,3}, {7,0,4},
    {0,2,2}, {6,6,6}, {0,3,6}, {0,2,0}, {1,1,1}, {7,7,3}, {4,4,4}, {7,0,7},
    /* 0x30..0x3F */
    {7,5,7}, {7,7,7}, {3,2,0}, {7,0,0}, {7,6,0}, {2,7,6}, {7,7,7}, {4,6,7},
    {0,0,0}, {7,5,0}, {6,3,7}, {5,6,7}, {3,6,0}, {6,5,7}, {0,7,7}, {1,2,0},
};

static const uint8_t s_dac3[8] = { 0x00, 0x24, 0x49, 0x6D, 0x92, 0xB6, 0xDB, 0xFF };
static uint32_t s_pal_rgb[64];
static int s_pal_ready = 0;

static void init_palette(void) {
    if (s_pal_ready) return;
    for (int i = 0; i < 64; i++) {
        uint32_t r = s_dac3[s_rp2c04_0004[i][0]];
        uint32_t g = s_dac3[s_rp2c04_0004[i][1]];
        uint32_t b = s_dac3[s_rp2c04_0004[i][2]];
        s_pal_rgb[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    s_pal_ready = 1;
}

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open CHR ROM: %s\n", path);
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

int suprmrio_ppu_load_roms(SuprmrioPPU *p, const char *rom_dir) {
    init_palette();
    memset(p, 0, sizeof(*p));
    if (!load_exact(rom_dir, "2b", &p->chr_rom[0x0000], 0x2000u) ||
        !load_exact(rom_dir, "2a", &p->chr_rom[0x2000], 0x2000u)) {
        return 0;
    }
    suprmrio_ppu_reset(p);
    return 1;
}

void suprmrio_ppu_reset(SuprmrioPPU *p) {
    init_palette();
    memset(&p->st, 0, sizeof(p->st));
    memset(p->fb, 0, sizeof(p->fb));
    p->nmi_count = 0u;
    p->sprite0_hits = 0u;
}

static inline uint8_t pal_mirror(uint16_t addr) {
    uint8_t idx = (uint8_t)(addr & 0x1Fu);
    if ((idx & 0x13u) == 0x10u) {
        idx &= (uint8_t)~0x10u;
    }
    return idx;
}

static uint8_t ppu_vram_read(const SuprmrioPPU *p, uint16_t addr) {
    addr &= 0x3FFFu;
    if (addr < 0x2000u) {
        uint16_t base = p->st.chr_bank ? 0x2000u : 0x0000u;
        return p->chr_rom[base + addr];
    }
    if (addr < 0x3F00u) {
        return p->st.nt_ram[addr & 0x0FFFu];
    }
    return p->st.pal_ram[pal_mirror(addr)] & 0x3Fu;
}

static void ppu_vram_write(SuprmrioPPU *p, uint16_t addr, uint8_t val) {
    addr &= 0x3FFFu;
    if (addr < 0x2000u) {
        return; /* CHR ROM is read-only */
    }
    if (addr < 0x3F00u) {
        p->st.nt_ram[addr & 0x0FFFu] = val;
        return;
    }
    p->st.pal_ram[pal_mirror(addr)] = (uint8_t)(val & 0x3Fu);
}

uint8_t suprmrio_ppu_read(SuprmrioPPU *p, uint16_t addr) {
    uint8_t reg = (uint8_t)(addr & 7u);
    uint8_t ret = p->st.io_latch;

    switch (reg) {
        case 2: /* $2002 PPUSTATUS */
            ret = (uint8_t)((p->st.status & 0xE0u) | (p->st.io_latch & 0x1Fu));
            p->st.status &= (uint8_t)~0x80u;
            p->st.write_toggle = 0u;
            p->st.io_latch = ret;
            break;

        case 4: /* $2004 OAMDATA */
            ret = p->st.oam[p->st.oam_addr];
            p->st.io_latch = ret;
            break;

        case 7: { /* $2007 PPUDATA */
            uint16_t a = p->st.v & 0x3FFFu;
            if (a >= 0x3F00u) {
                ret = (uint8_t)((p->st.pal_ram[pal_mirror(a)] & 0x3Fu) | (p->st.io_latch & 0xC0u));
                /* Buffer receives underlying nametable byte mirrored at a - 0x1000 */
                p->st.read_buf = p->st.nt_ram[a & 0x0FFFu];
            } else {
                ret = p->st.read_buf;
                p->st.read_buf = ppu_vram_read(p, a);
            }
            p->st.v = (uint16_t)((p->st.v + ((p->st.ctrl & 0x04u) ? 32u : 1u)) & 0x7FFFu);
            p->st.io_latch = ret;
            break;
        }

        default:
            break;
    }
    return ret;
}

void suprmrio_ppu_write(SuprmrioPPU *p, M6502CPU *cpu, uint16_t addr, uint8_t val) {
    uint8_t reg = (uint8_t)(addr & 7u);
    p->st.io_latch = val;

    switch (reg) {
        case 0: { /* $2000 PPUCTRL */
            uint8_t prev = p->st.ctrl;
            p->st.ctrl = val;
            p->st.t = (uint16_t)((p->st.t & 0x73FFu) | (((uint16_t)(val & 0x03u)) << 10));
            if (!(prev & 0x80u) && (val & 0x80u) && (p->st.status & 0x80u)) {
                m6502_set_nmi(cpu, 1);
                p->nmi_count++;
            } else if (!(val & 0x80u)) {
                m6502_set_nmi(cpu, 0);
            }
            break;
        }

        case 1: /* $2001 PPUMASK */
            p->st.mask = val;
            break;

        case 3: /* $2003 OAMADDR */
            p->st.oam_addr = val;
            break;

        case 4: /* $2004 OAMDATA */
            p->st.oam[p->st.oam_addr++] = val;
            break;

        case 5: /* $2005 PPUSCROLL */
            if (!p->st.write_toggle) {
                p->st.t = (uint16_t)((p->st.t & 0x7FE0u) | (val >> 3));
                p->st.fine_x = (uint8_t)(val & 0x07u);
                p->st.write_toggle = 1u;
            } else {
                p->st.t = (uint16_t)((p->st.t & 0x0C1Fu)
                                     | (((uint16_t)(val & 0x07u)) << 12)
                                     | (((uint16_t)(val & 0xF8u)) << 2));
                p->st.write_toggle = 0u;
            }
            break;

        case 6: /* $2006 PPUADDR */
            if (!p->st.write_toggle) {
                p->st.t = (uint16_t)((p->st.t & 0x00FFu) | (((uint16_t)(val & 0x3Fu)) << 8));
                p->st.write_toggle = 1u;
            } else {
                p->st.t = (uint16_t)((p->st.t & 0x7F00u) | val);
                p->st.v = p->st.t;
                p->st.write_toggle = 0u;
            }
            break;

        case 7: /* $2007 PPUDATA */
            ppu_vram_write(p, p->st.v, val);
            p->st.v = (uint16_t)((p->st.v + ((p->st.ctrl & 0x04u) ? 32u : 1u)) & 0x7FFFu);
            break;

        default:
            break;
    }
}

void suprmrio_ppu_oam_dma(SuprmrioPPU *p, M6502CPU *cpu, uint8_t page) {
    uint16_t base = (uint16_t)page << 8;
    for (unsigned i = 0; i < 256u; i++) {
        uint8_t val = m6502_r8(cpu, (uint16_t)(base + i));
        p->st.oam[(uint8_t)(p->st.oam_addr + i)] = val;
    }
    cpu->cycles += 513u;
}

static inline void ppu_inc_coarse_x(uint16_t *v) {
    if ((*v & 0x001Fu) == 31u) {
        *v &= (uint16_t)~0x001Fu;
        *v ^= 0x0400u;
    } else {
        (*v)++;
    }
}

static inline void ppu_inc_y(uint16_t *v) {
    if ((*v & 0x7000u) != 0x7000u) {
        *v = (uint16_t)(*v + 0x1000u);
    } else {
        *v &= (uint16_t)~0x7000u;
        uint16_t cy = (uint16_t)((*v & 0x03E0u) >> 5);
        if (cy == 29u) {
            cy = 0u;
            *v ^= 0x0800u;
        } else if (cy == 31u) {
            cy = 0u;
        } else {
            cy++;
        }
        *v = (uint16_t)((*v & ~0x03E0u) | (cy << 5));
    }
}

void suprmrio_ppu_render_scanline(SuprmrioPPU *p, int y) {
    if (y < 0 || y >= SUPRMRIO_FB_H) return;
    uint32_t *dst = &p->fb[y * SUPRMRIO_FB_W];
    uint8_t bg_on  = (p->st.mask & 0x08u) != 0u;
    uint8_t spr_on = (p->st.mask & 0x10u) != 0u;

    uint8_t backdrop_idx = (p->st.pal_ram[0] & 0x3Fu);
    if (!bg_on && !spr_on) {
        if ((p->st.v & 0x3F00u) == 0x3F00u) {
            backdrop_idx = p->st.pal_ram[pal_mirror(p->st.v)] & 0x3Fu;
        }
        uint32_t col = s_pal_rgb[backdrop_idx];
        for (int x = 0; x < SUPRMRIO_FB_W; x++) dst[x] = col;
        return;
    }

    /* Copy horizontal bits from t to v at start of visible scanline */
    p->st.v = (uint16_t)((p->st.v & 0x7BE0u) | (p->st.t & 0x041Fu));

    uint8_t bg_opaque[SUPRMRIO_FB_W];
    memset(bg_opaque, 0, sizeof(bg_opaque));

    uint16_t chr_base = p->st.chr_bank ? 0x2000u : 0x0000u;
    uint16_t bg_pat_base = (p->st.ctrl & 0x10u) ? 0x1000u : 0x0000u;
    uint32_t bg_col = s_pal_rgb[backdrop_idx];
    uint8_t  show_bg_left  = (p->st.mask & 0x02u) != 0u;
    uint8_t  show_spr_left = (p->st.mask & 0x04u) != 0u;

    if (bg_on) {
        uint16_t vcur = p->st.v;
        uint8_t fine_x = p->st.fine_x & 7u;
        uint8_t fine_y = (uint8_t)((vcur >> 12) & 7u);

        int px = 0;
        while (px < SUPRMRIO_FB_W) {
            uint16_t nt_addr = (uint16_t)(0x2000u | (vcur & 0x0FFFu));
            uint16_t at_addr = (uint16_t)(0x23C0u | (vcur & 0x0C00u)
                                          | ((vcur >> 4) & 0x38u)
                                          | ((vcur >> 2) & 0x07u));
            uint8_t tile = p->st.nt_ram[nt_addr & 0x0FFFu];
            uint8_t attr = p->st.nt_ram[at_addr & 0x0FFFu];
            uint8_t shift = (uint8_t)(((vcur & 0x40u) ? 4u : 0u) | ((vcur & 0x02u) ? 2u : 0u));
            uint8_t pal_hi = (uint8_t)(((attr >> shift) & 0x03u) << 2);

            uint16_t paddr = (uint16_t)(chr_base + bg_pat_base + ((uint16_t)tile << 4) + fine_y);
            uint8_t lo = p->chr_rom[paddr & 0x3FFFu];
            uint8_t hi = p->chr_rom[(paddr + 8u) & 0x3FFFu];

            int start_bx = (px == 0) ? (int)fine_x : 0;
            for (int bx = start_bx; bx < 8 && px < SUPRMRIO_FB_W; bx++, px++) {
                if (px < 8 && !show_bg_left) {
                    dst[px] = bg_col;
                    continue;
                }
                int bit = 7 - bx;
                uint8_t pix = (uint8_t)(((lo >> bit) & 1u) | (((hi >> bit) & 1u) << 1));
                if (pix) {
                    bg_opaque[px] = 1u;
                    dst[px] = s_pal_rgb[p->st.pal_ram[pal_hi | pix] & 0x3Fu];
                } else {
                    dst[px] = bg_col;
                }
            }
            ppu_inc_coarse_x(&vcur);
        }
    } else {
        for (int x = 0; x < SUPRMRIO_FB_W; x++) dst[x] = bg_col;
    }

    if (spr_on) {
        int spr_h = (p->st.ctrl & 0x20u) ? 16 : 8;
        uint16_t spr_pat_base = (p->st.ctrl & 0x08u) ? 0x1000u : 0x0000u;
        uint8_t spr_drawn[SUPRMRIO_FB_W];
        memset(spr_drawn, 0, sizeof(spr_drawn));
        int on_line = 0;

        for (int i = 0; i < 64; i++) {
            int sy = (int)p->st.oam[i * 4 + 0] + 1;
            int row = y - sy;
            if (row < 0 || row >= spr_h) continue;
            if (on_line >= 8) {
                p->st.status |= 0x20u; /* Sprite overflow */
                break;
            }
            on_line++;

            uint8_t tile = p->st.oam[i * 4 + 1];
            uint8_t attr = p->st.oam[i * 4 + 2];
            int sx = (int)p->st.oam[i * 4 + 3];
            uint8_t flip_h = (attr & 0x40u) != 0u;
            uint8_t flip_v = (attr & 0x80u) != 0u;
            uint8_t behind = (attr & 0x20u) != 0u;
            uint8_t pal_hi = (uint8_t)(0x10u | ((attr & 0x03u) << 2));

            int trow = flip_v ? (spr_h - 1 - row) : row;
            uint16_t paddr;
            if (spr_h == 16) {
                uint16_t bank = (tile & 1u) ? 0x1000u : 0x0000u;
                uint16_t tnum = (uint16_t)(tile & 0xFEu) + (uint16_t)((trow >= 8) ? 1u : 0u);
                paddr = (uint16_t)(chr_base + bank + (tnum << 4) + (trow & 7));
            } else {
                paddr = (uint16_t)(chr_base + spr_pat_base + ((uint16_t)tile << 4) + trow);
            }
            uint8_t lo = p->chr_rom[paddr & 0x3FFFu];
            uint8_t hi = p->chr_rom[(paddr + 8u) & 0x3FFFu];

            for (int bx = 0; bx < 8; bx++) {
                int px = sx + bx;
                if (px >= SUPRMRIO_FB_W) break;
                if (px < 8 && !show_spr_left) continue;
                int bit = flip_h ? bx : (7 - bx);
                uint8_t pix = (uint8_t)(((lo >> bit) & 1u) | (((hi >> bit) & 1u) << 1));
                if (!pix) continue;

                /* Exact Sprite 0 Hit */
                if (i == 0 && bg_on && bg_opaque[px] && px < 255 &&
                    (px >= 8 || (show_bg_left && show_spr_left))) {
                    if (!(p->st.status & 0x40u)) {
                        p->st.status |= 0x40u;
                        p->sprite0_hits++;
                    }
                }

                if (spr_drawn[px]) continue;
                spr_drawn[px] = 1u;
                if (!behind || !bg_opaque[px]) {
                    dst[px] = s_pal_rgb[p->st.pal_ram[pal_hi | pix] & 0x3Fu];
                }
            }
        }
    }

    ppu_inc_y(&p->st.v);
}

int suprmrio_ppu_save_ppm(const SuprmrioPPU *p, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return 0;
    fprintf(fp, "P6\n%d %d\n255\n", SUPRMRIO_FB_W, SUPRMRIO_FB_H);
    uint8_t row[SUPRMRIO_FB_W * 3];
    for (int y = 0; y < SUPRMRIO_FB_H; y++) {
        for (int x = 0; x < SUPRMRIO_FB_W; x++) {
            uint32_t px = p->fb[y * SUPRMRIO_FB_W + x];
            row[x * 3 + 0] = (uint8_t)((px >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((px >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(px & 0xFFu);
        }
        fwrite(row, 1, sizeof(row), fp);
    }
    fclose(fp);
    return 1;
}

#include "k052109.h"

#include <stdio.h>
#include <string.h>

static int load_32word_half(const char *rom_dir, const char *name, uint8_t *dst, int off2) {
    uint8_t buf[0x40000];
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open K052109 ROM: %s\n", path);
        return 0;
    }
    size_t got = fread(buf, 1, sizeof(buf), fp);
    fclose(fp);
    if (got != sizeof(buf)) {
        fprintf(stderr, "[ERROR] Unexpected size in %s: %zu != %zu\n", path, got, sizeof(buf));
        return 0;
    }
    for (size_t i = 0; i < sizeof(buf); i += 2u) {
        dst[i * 2u + (size_t)off2 + 0u] = buf[i + 0u];
        dst[i * 2u + (size_t)off2 + 1u] = buf[i + 1u];
    }
    return 1;
}

static void decode_tiles(K052109 *k) {
    /* MAME charlayout: 8x8 4-bpp, plane offsets { 24, 16, 8, 0 }, 32 bytes/tile */
    for (uint32_t t = 0; t < 16384u; t++) {
        const uint8_t *src = &k->raw_rom[t * 32u];
        uint8_t *dst       = k->tiles[t];
        for (uint32_t y = 0; y < 8u; y++) {
            uint8_t b3 = src[y * 4u + 3u]; /* MSB plane (offset 24) */
            uint8_t b2 = src[y * 4u + 2u]; /* plane offset 16 */
            uint8_t b1 = src[y * 4u + 1u]; /* plane offset 8 */
            uint8_t b0 = src[y * 4u + 0u]; /* LSB plane (offset 0) */
            for (uint32_t x = 0; x < 8u; x++) {
                int sh = 7 - (int)x;
                uint8_t p = (uint8_t)(
                    (((b3 >> sh) & 1u) << 3) |
                    (((b2 >> sh) & 1u) << 2) |
                    (((b1 >> sh) & 1u) << 1) |
                    (((b0 >> sh) & 1u) << 0)
                );
                dst[y * 8u + x] = p;
            }
        }
    }
}

int k052109_load_roms(K052109 *k, const char *rom_dir,
                      const char *rom_lo, const char *rom_hi) {
    memset(k, 0, sizeof(*k));
    if (!load_32word_half(rom_dir, rom_lo, k->raw_rom, 0)) return 0;
    if (!load_32word_half(rom_dir, rom_hi, k->raw_rom, 2)) return 0;
    decode_tiles(k);
    return 1;
}

void k052109_reset(K052109 *k) {
    memset(&k->st, 0, sizeof(k->st));
}

uint8_t k052109_read(const K052109 *k, uint16_t offset) {
    offset &= 0x3FFFu;
    if (!k->st.rmrd_line) {
        return k->st.ram[offset];
    }
    /* RMRD ROM test mode: crimfght tile_callback(layer=0, bank, code, color) */
    uint32_t code  = (uint32_t)(offset & 0x1FFFu) >> 5;
    uint32_t color = k->st.romsubbank;
    uint32_t bank  = (uint32_t)(k->st.charrombank[(color & 0x0Cu) >> 2] >> 2);
    bank |= (uint32_t)(k->st.charrombank_2[(color & 0x0Cu) >> 2] >> 2);
    code |= ((color & 0x1Fu) << 8) | (bank << 13);
    uint32_t addr = ((code << 5) + (uint32_t)(offset & 0x1Fu)) & (sizeof(k->raw_rom) - 1u);
    return k->raw_rom[addr];
}

void k052109_write(K052109 *k, uint16_t offset, uint8_t data) {
    offset &= 0x3FFFu;
    k->st.ram[offset] = data;

    if ((offset & 0x1FFFu) < 0x1800u) {
        return;
    }
    switch (offset) {
        case 0x1C00u:
            k->st.addrmap = data;
            break;
        case 0x1C80u:
            k->st.scrollctrl = data;
            break;
        case 0x1D00u:
            k->st.irq_control = data;
            break;
        case 0x1D80u:
            k->st.charrombank[0] = (uint8_t)(data & 0x0Fu);
            k->st.charrombank[1] = (uint8_t)((data >> 4) & 0x0Fu);
            break;
        case 0x1E00u:
        case 0x3E00u:
            k->st.romsubbank = data;
            break;
        case 0x1E80u:
            k->st.tileflip_enable = (uint8_t)(data & 0x07u);
            break;
        case 0x1F00u:
            k->st.charrombank[2] = (uint8_t)(data & 0x0Fu);
            k->st.charrombank[3] = (uint8_t)((data >> 4) & 0x0Fu);
            break;
        case 0x3D80u:
            k->st.charrombank_2[0] = (uint8_t)(data & 0x0Fu);
            k->st.charrombank_2[1] = (uint8_t)((data >> 4) & 0x0Fu);
            break;
        case 0x3F00u:
            k->st.charrombank_2[2] = (uint8_t)(data & 0x0Fu);
            k->st.charrombank_2[3] = (uint8_t)((data >> 4) & 0x0Fu);
            break;
        default:
            break;
    }
}

void k052109_draw_layer(const K052109 *k, const uint32_t *pal_rgb,
                        uint32_t *fb, uint8_t *prio_buf,
                        int layer, int opaque, uint8_t prio_val) {
    static const int k_rows_table[4] = { 1, 1, 32, 256 };
    const uint8_t *cram = &k->st.ram[(uint32_t)layer * 0x0800u];
    const uint8_t *vram = &k->st.ram[0x2000u + (uint32_t)layer * 0x0800u];
    int scrolldx        = (layer == 0) ? -96 : -90;
    int flip_screen     = (k->st.tileflip_enable & 1u) != 0u;
    uint8_t pbit        = (uint8_t)(1u << prio_val);

    int rows = 1, cols = 1;
    const uint8_t *sram_y = NULL;
    const uint8_t *sram_x = NULL;
    if (layer == 1 || layer == 2) {
        int tmap = layer - 1;
        uint8_t sc = (uint8_t)((k->st.scrollctrl >> (tmap * 3)) & 7u);
        rows = k_rows_table[sc & 3u];
        cols = (sc & 4u) ? 64 : 1;
        uint32_t tmask = tmap ? 0x2000u : 0u;
        sram_y = &k->st.ram[0x1800u | tmask];
        sram_x = &k->st.ram[0x1A00u | tmask];
    }

    int base_sx = 0, base_sy = 0;
    if (sram_x && rows == 1) {
        base_sx = (int)sram_x[0] + 256 * (int)sram_x[1];
    }
    if (sram_y && cols == 1) {
        base_sy = (int)sram_y[12];
    }

    for (int py = 0; py < 224; py++) {
        int sy = 16 + py; /* visible Y = 16..239 */
        int eff_sy = flip_screen ? (255 - sy) : sy;

        int scroll_x = base_sx;
        if (sram_x && rows > 1) {
            int r_idx = (rows == 256) ? (eff_sy & 0xFF) : (eff_sy & 0xF8);
            scroll_x = (int)sram_x[2 * r_idx] + 256 * (int)sram_x[2 * r_idx + 1];
        }

        uint32_t *fb_row   = &fb[py * 320];
        uint8_t  *prio_row = &prio_buf[py * 320];

        for (int x = 0; x < 320; x++) {
            int eff_x = flip_screen ? (319 - x) : x;
            int src_x = (eff_x + scroll_x - scrolldx) & 511;

            int scroll_y = base_sy;
            if (sram_y && cols > 1) {
                int c_idx = (src_x >> 3) & 0x3F;
                scroll_y = (int)sram_y[c_idx];
            }
            int src_y = (eff_sy + scroll_y) & 255;

            int tidx  = (src_y >> 3) * 64 + (src_x >> 3);
            uint8_t attr = cram[tidx];
            uint8_t bank_reg = k->st.charrombank[(attr & 0x0Cu) >> 2];
            if (!(k->st.addrmap & 0x40u)) {
                attr = (uint8_t)((attr & 0xF3u) | ((bank_reg & 0x03u) << 2));
            }
            uint32_t bank = (uint32_t)(bank_reg >> 2);
            int flipx = ((attr & 0x20u) != 0u) && ((k->st.tileflip_enable & 0x02u) != 0u);
            int flipy = ((attr & 0x02u) != 0u) && ((k->st.tileflip_enable & 0x04u) != 0u);

            uint32_t code = ((uint32_t)vram[tidx] | ((uint32_t)(attr & 0x1Fu) << 8) | (bank << 13)) & 0x3FFFu;
            uint32_t cbase = (uint32_t)(layer * 4 + ((attr & 0xC0u) >> 6)) * 16u;

            int tx = src_x & 7;
            int ty = src_y & 7;
            if (flipx) tx = 7 - tx;
            if (flipy) ty = 7 - ty;

            uint8_t pen = k->tiles[code][ty * 8 + tx];
            if (opaque) {
                fb_row[x] = pal_rgb[(cbase | pen) & 511u];
                if (prio_val) prio_row[x] |= pbit;
            } else if (pen != 0u) {
                fb_row[x] = pal_rgb[(cbase | pen) & 511u];
                prio_row[x] |= pbit;
            }
        }
    }
}

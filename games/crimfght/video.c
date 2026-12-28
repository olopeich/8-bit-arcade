#include "video.h"

#include <stdio.h>
#include <string.h>

int crimfght_video_load_roms(CrimfghtVideo *v, const char *rom_dir) {
    memset(v, 0, sizeof(*v));
    if (!k052109_load_roms(&v->k052109, rom_dir, "821k06.k13", "821k07.k19")) return 0;
    if (!k051960_load_roms(&v->k051960, rom_dir, "821k04.k2", "821k05.k8"))   return 0;
    return 1;
}

void crimfght_video_reset(CrimfghtVideo *v) {
    k052109_reset(&v->k052109);
    k051960_reset(&v->k051960);
    memset(v->fb, 0, sizeof(v->fb));
    memset(v->prio_buf, 0, sizeof(v->prio_buf));
}

void crimfght_video_render(CrimfghtVideo *v, const uint8_t *palram) {
    /* MAME palette_device::xBGR_555 (big-endian 16-bit pairs, 512 entries) */
    for (int i = 0; i < 512; i++) {
        uint16_t raw = ((uint16_t)palram[i * 2] << 8) | (uint16_t)palram[i * 2 + 1];
        uint8_t r5 = (uint8_t)(raw & 0x1Fu);
        uint8_t g5 = (uint8_t)((raw >> 5) & 0x1Fu);
        uint8_t b5 = (uint8_t)((raw >> 10) & 0x1Fu);
        uint8_t r  = (uint8_t)((r5 << 3) | (r5 >> 2));
        uint8_t g  = (uint8_t)((g5 << 3) | (g5 >> 2));
        uint8_t b  = (uint8_t)((b5 << 3) | (b5 >> 2));
        v->pal_rgb[i] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }

    /* Exact crimfght_state::screen_update draw order */
    memset(v->prio_buf, 0, sizeof(v->prio_buf));
    k052109_draw_layer(&v->k052109, v->pal_rgb, v->fb, v->prio_buf, 1, 1, 0u);
    k052109_draw_layer(&v->k052109, v->pal_rgb, v->fb, v->prio_buf, 1, 0, 1u);
    k052109_draw_layer(&v->k052109, v->pal_rgb, v->fb, v->prio_buf, 2, 0, 2u);
    k052109_draw_layer(&v->k052109, v->pal_rgb, v->fb, v->prio_buf, 0, 0, 4u);
    k051960_draw_sprites(&v->k051960, v->pal_rgb, v->fb, v->prio_buf);
}

int crimfght_video_save_ppm(const CrimfghtVideo *v, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return 0;
    fprintf(fp, "P6\n%d %d\n255\n", CRIMFGHT_FB_W, CRIMFGHT_FB_H);
    for (int i = 0; i < CRIMFGHT_FB_W * CRIMFGHT_FB_H; i++) {
        uint32_t c = v->fb[i];
        uint8_t rgb[3] = {
            (uint8_t)((c >> 16) & 0xFFu),
            (uint8_t)((c >>  8) & 0xFFu),
            (uint8_t)(c & 0xFFu),
        };
        fwrite(rgb, 1, 3, fp);
    }
    fclose(fp);
    return 1;
}

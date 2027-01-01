#include "okim6295.h"

#include <math.h>
#include <string.h>

/* Exact OKI MSM6295 volume & ADPCM tables (MAME okim6295.cpp:59-77, okiadpcm.cpp) */
static const float s_vol_table[16] = {
    32.0f / 32.0f, 22.0f / 32.0f, 16.0f / 32.0f, 11.0f / 32.0f,
     8.0f / 32.0f,  6.0f / 32.0f,  4.0f / 32.0f,  3.0f / 32.0f,
     2.0f / 32.0f,  0.0f,          0.0f,          0.0f,
     0.0f,          0.0f,          0.0f,          0.0f
};

static const int s_index_shift[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
static int       s_diff_lookup[49 * 16];
static int       s_tables_ready = 0;

void okim6295_init_tables(void) {
    if (s_tables_ready) {
        return;
    }
    static const int nbl2bit[16][4] = {
        {  1, 0, 0, 0 }, {  1, 0, 0, 1 }, {  1, 0, 1, 0 }, {  1, 0, 1, 1 },
        {  1, 1, 0, 0 }, {  1, 1, 0, 1 }, {  1, 1, 1, 0 }, {  1, 1, 1, 1 },
        { -1, 0, 0, 0 }, { -1, 0, 0, 1 }, { -1, 0, 1, 0 }, { -1, 0, 1, 1 },
        { -1, 1, 0, 0 }, { -1, 1, 0, 1 }, { -1, 1, 1, 0 }, { -1, 1, 1, 1 },
    };
    for (int step = 0; step <= 48; step++) {
        int stepval = (int)floor(16.0 * pow(11.0 / 10.0, (double)step));
        for (int nib = 0; nib < 16; nib++) {
            s_diff_lookup[step * 16 + nib] = nbl2bit[nib][0] * (
                stepval * nbl2bit[nib][1] +
                (stepval / 2) * nbl2bit[nib][2] +
                (stepval / 4) * nbl2bit[nib][3] +
                (stepval / 8)
            );
        }
    }
    s_tables_ready = 1;
}

void okim6295_reset(OkiM6295 *o, uint8_t pin7) {
    okim6295_init_tables();
    memset(o, 0, sizeof(*o));
    o->command = -1;
    o->pin7 = pin7 ? 1u : 0u;
}

uint8_t okim6295_read(const OkiM6295 *o) {
    uint8_t res = 0xF0u;
    for (int v = 0; v < OKIM6295_VOICES; v++) {
        if (o->voice[v].playing) {
            res |= (uint8_t)(1u << v);
        }
    }
    return res;
}

void okim6295_write(OkiM6295 *o, uint8_t data, const uint8_t *rom, uint32_t rom_size) {
    if (o->command != -1) {
        int voicemask = (int)(data >> 4);
        uint32_t base = (uint32_t)o->command * 8u;
        uint32_t start = 0u, stop = 0u;
        if (rom && base + 5u < rom_size) {
            start = (((uint32_t)rom[base + 0] << 16) |
                     ((uint32_t)rom[base + 1] << 8)  |
                     ((uint32_t)rom[base + 2])) & 0x3FFFFu;
            stop  = (((uint32_t)rom[base + 3] << 16) |
                     ((uint32_t)rom[base + 4] << 8)  |
                     ((uint32_t)rom[base + 5])) & 0x3FFFFu;
        }
        for (int v = 0; v < OKIM6295_VOICES; v++, voicemask >>= 1) {
            if ((voicemask & 1) == 0) {
                continue;
            }
            OkiM6295Voice *vc = &o->voice[v];
            if (!vc->playing && start < stop && stop < rom_size) {
                vc->playing     = 1u;
                vc->base_offset = start;
                vc->sample      = 0u;
                vc->count       = 2u * (stop - start + 1u);
                vc->signal      = 0;
                vc->step        = 0;
                vc->volume_idx  = (uint8_t)(data & 0x0Fu);
                o->starts++;
            }
        }
        o->command = -1;
    } else if (data & 0x80u) {
        o->command = (int16_t)(data & 0x7Fu);
    } else {
        int voicemask = (int)(data >> 3);
        for (int v = 0; v < OKIM6295_VOICES; v++, voicemask >>= 1) {
            if (voicemask & 1) {
                if (o->voice[v].playing) {
                    o->stops++;
                }
                o->voice[v].playing = 0u;
            }
        }
    }
}

static float step_oki_tick(OkiM6295 *o, const uint8_t *rom, uint32_t rom_size) {
    if (!rom || rom_size == 0u) {
        return 0.0f;
    }
    float sum = 0.0f;
    for (int v = 0; v < OKIM6295_VOICES; v++) {
        OkiM6295Voice *vc = &o->voice[v];
        if (!vc->playing) {
            continue;
        }
        uint32_t addr = vc->base_offset + (vc->sample >> 1);
        if (addr >= rom_size) {
            vc->playing = 0u;
            continue;
        }
        uint8_t b = rom[addr];
        uint8_t nib = (uint8_t)((b >> (((vc->sample & 1u) << 2) ^ 4u)) & 0x0Fu);

        int32_t next = vc->signal + s_diff_lookup[vc->step * 16 + nib];
        if (next > 2047)  next = 2047;
        if (next < -2048) next = -2048;
        vc->signal = next;

        vc->step += s_index_shift[nib & 7u];
        if (vc->step > 48) vc->step = 48;
        if (vc->step < 0)  vc->step = 0;

        sum += ((float)vc->signal * s_vol_table[vc->volume_idx & 0x0Fu]) * (1.0f / 2048.0f);
        o->samples_stepped++;

        if (++vc->sample >= vc->count) {
            vc->playing = 0u;
        }
    }
    return sum;
}

float okim6295_render_sample(OkiM6295 *o, const uint8_t *rom, uint32_t rom_size,
                             double clock_hz, double out_rate) {
    double divisor = o->pin7 ? 132.0 : 165.0;
    double step_rate = clock_hz / divisor;
    o->sample_accum += step_rate / out_rate;
    while (o->sample_accum >= 1.0) {
        o->sample_accum -= 1.0;
        o->last_out = step_oki_tick(o, rom, rom_size);
    }
    return o->last_out;
}

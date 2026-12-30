#include "msm5205.h"

#include <math.h>
#include <string.h>

/* Exact OKI MSM5205 ADPCM tables matching MAME src/devices/sound/msm5205.cpp:125-159 */
static const int s_index_shift[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
static int       s_diff_lookup[49 * 16];
static int       s_tables_ready = 0;

void msm5205_init_tables(void) {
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

void msm5205_reset(MSM5205 *m) {
    msm5205_init_tables();
    memset(m, 0, sizeof(*m));
    m->bitwidth = 4u;
}

void msm5205_playmode_w(MSM5205 *m, uint8_t mode) {
    m->s1 = (uint8_t)(mode & 1u);
    m->s2 = (uint8_t)((mode >> 1) & 1u);
    m->bitwidth = (uint8_t)((mode & 4u) ? 4u : 3u);
}

void msm5205_reset_w(MSM5205 *m, uint8_t state) {
    m->reset = state ? 1u : 0u;
    if (m->reset) {
        m->signal = 0;
        m->step = 0;
    }
}

void msm5205_data_w(MSM5205 *m, uint8_t data) {
    if (m->bitwidth == 4u) {
        m->data = (uint8_t)(data & 0x0Fu);
    } else {
        m->data = (uint8_t)((data & 0x07u) << 1);
    }
}

int msm5205_prescaler(const MSM5205 *m) {
    if (m->s1) {
        return m->s2 ? 0 : 48;
    }
    return m->s2 ? 64 : 96;
}

void msm5205_step_adpcm(MSM5205 *m) {
    if (m->reset) {
        m->signal = 0;
        m->step = 0;
        return;
    }
    uint8_t val = m->data;
    int32_t next = m->signal + s_diff_lookup[m->step * 16 + (val & 15u)];
    if (next > 2047)  next = 2047;
    if (next < -2048) next = -2048;
    m->signal = next;

    m->step += s_index_shift[val & 7u];
    if (m->step > 48) m->step = 48;
    if (m->step < 0)  m->step = 0;
}

float msm5205_output(const MSM5205 *m) {
    return (float)m->signal * (1.0f / 2048.0f);
}

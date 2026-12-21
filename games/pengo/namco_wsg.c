#include "namco_wsg.h"

#include <string.h>

void namco_wsg_reset(NamcoWsg *w) {
    memset(&w->st, 0, sizeof(w->st));
    w->st.sound_enable = 1u;
}

void namco_wsg_set_enable(NamcoWsg *w, int enable) {
    w->st.sound_enable = enable ? 1u : 0u;
}

/* Exact register layout from MAME src/devices/sound/namco.cpp:270-336 */
void namco_wsg_write(NamcoWsg *w, uint8_t offset, uint8_t data) {
    if (offset >= 0x20u) {
        return;
    }
    data &= 0x0Fu;
    w->st.reg_writes++;
    if (w->st.regs[offset] == data) {
        return;
    }
    w->st.regs[offset] = data;

    int ch;
    if (offset < 0x10u) {
        if (offset < 5u) return;
        ch = (offset - 5) / 5;
    } else if (offset == 0x10u) {
        ch = 0;
    } else {
        ch = (offset - 0x11) / 5;
    }
    if (ch < 0 || ch >= 3) {
        return;
    }

    NamcoVoice *v = &w->st.v[ch];
    uint8_t rel = (uint8_t)(offset - ch * 5);
    switch (rel) {
        case 0x05u:
            v->waveform = data & 0x07u;
            break;
        case 0x10u:
        case 0x11u:
        case 0x12u:
        case 0x13u:
        case 0x14u: {
            uint32_t f = (ch == 0) ? (uint32_t)w->st.regs[0x10] : 0u;
            f |= (uint32_t)w->st.regs[ch * 5 + 0x11] << 4;
            f |= (uint32_t)w->st.regs[ch * 5 + 0x12] << 8;
            f |= (uint32_t)w->st.regs[ch * 5 + 0x13] << 12;
            f |= (uint32_t)w->st.regs[ch * 5 + 0x14] << 16;
            v->frequency = f;
            break;
        }
        case 0x15u:
            v->volume = data;
            break;
        default:
            break;
    }
}

int namco_wsg_tick_96k(NamcoWsg *w) {
    if (!w->st.sound_enable) {
        return 0;
    }
    int sum = 0;
    for (int ch = 0; ch < 3; ch++) {
        NamcoVoice *v = &w->st.v[ch];
        if (v->volume == 0u) {
            continue;
        }
        uint32_t idx = (v->counter >> 15) & 0x1Fu;
        int samp = (int)(w->wave_prom[(v->waveform << 5) | idx] & 0x0Fu) - 8;
        sum += samp * (int)v->volume;
        v->counter = (v->counter + v->frequency) & 0xFFFFFu;
    }
    return sum;
}

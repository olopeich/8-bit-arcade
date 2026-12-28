#include "k007232.h"

#include <string.h>

void k007232_reset(K007232 *k) {
    memset(k, 0, sizeof(*k));
    k->ch[0].counter = 0x1000;
    k->ch[1].counter = 0x1000;
    k->ch[0].vol[0]  = 255u;
    k->ch[0].vol[1]  = 0u;
    k->ch[1].vol[0]  = 0u;
    k->ch[1].vol[1]  = 255u;
}

static inline uint8_t k_sample(const uint8_t *rom, uint32_t rom_size, uint32_t bank, uint32_t addr) {
    if (!rom || rom_size == 0u) return 0x80u;
    uint32_t idx = (bank + (addr & 0x1FFFFu)) & (rom_size - 1u);
    return rom[idx];
}

static void k_start(K007232 *k, int ch_idx) {
    K007232Chan *ch = &k->ch[ch_idx & 1];
    if (ch->start < 0x20000u) {
        ch->play    = 1u;
        ch->addr    = ch->start;
        ch->counter = 0x1000;
        k->key_ons++;
    }
}

void k007232_set_bank(K007232 *k, int chan_a_bank, int chan_b_bank) {
    k->ch[0].bank = (uint32_t)(chan_a_bank & 1) << 17;
    k->ch[1].bank = (uint32_t)(chan_b_bank & 1) << 17;
}

void k007232_set_volume(K007232 *k, int ch, uint8_t vol_a, uint8_t vol_b) {
    k->ch[ch & 1].vol[0] = vol_a;
    k->ch[ch & 1].vol[1] = vol_b;
}

uint8_t k007232_read(K007232 *k, uint8_t offset, const uint8_t *rom, uint32_t rom_size) {
    (void)rom;
    (void)rom_size;
    offset &= 0x0Fu;
    if (offset == 5u || offset == 11u) {
        k_start(k, (offset == 11u) ? 1 : 0);
    }
    return 0u;
}

void k007232_write(K007232 *k, uint8_t offset, uint8_t data, const uint8_t *rom, uint32_t rom_size) {
    (void)rom;
    (void)rom_size;
    offset &= 0x0Fu;
    k->reg_writes++;
    k->wreg[offset] = data;

    if (offset == 12u) {
        /* Crime Fighters external volume latch: lo nibble = ch A, hi nibble = ch B */
        k007232_set_volume(k, 0, (uint8_t)((data & 0x0Fu) * 0x11u), 0u);
        k007232_set_volume(k, 1, 0u, (uint8_t)((data >> 4) * 0x11u));
        return;
    }
    if (offset == 13u) {
        /* Loop enable flags */
        return;
    }
    if (offset < 12u) {
        int ch_idx = (offset >= 6u) ? 1 : 0;
        int base   = ch_idx ? 6 : 0;
        K007232Chan *ch = &k->ch[ch_idx];
        switch (offset - base) {
            case 0:
            case 1:
                ch->step = (uint16_t)(((uint16_t)(k->wreg[base + 1] & 0x0Fu) << 8) | k->wreg[base]);
                break;
            case 2:
            case 3:
            case 4:
                ch->start = ((uint32_t)(k->wreg[base + 4] & 0x01u) << 16)
                          | ((uint32_t)k->wreg[base + 3] << 8)
                          | (uint32_t)k->wreg[base + 2];
                break;
            case 5:
                k_start(k, ch_idx);
                break;
        }
    }
}

static void k_step_one(K007232 *k, const uint8_t *rom, uint32_t rom_size) {
    int32_t out_a = 0;
    int32_t out_b = 0;
    for (int i = 0; i < 2; i++) {
        K007232Chan *ch = &k->ch[i];
        if (!ch->play) continue;

        uint32_t addr = ch->addr & 0x1FFFFu;
        while (ch->counter <= (int32_t)ch->step) {
            uint8_t sb = k_sample(rom, rom_size, ch->bank, addr++);
            if (addr >= 0x20000u || (sb & 0x80u)) {
                if (k->wreg[13] & (1u << i)) {
                    addr = ch->start & 0x1FFFFu;
                } else {
                    ch->play = 0u;
                    break;
                }
            }
            ch->counter += (0x1000 - (int32_t)ch->step);
        }
        ch->addr = addr;
        if (!ch->play) continue;

        ch->counter -= 32;
        int32_t s = (int32_t)(k_sample(rom, rom_size, ch->bank, addr) & 0x7Fu) - 0x40;
        out_a += s * (int32_t)(ch->vol[0] * 2);
        out_b += s * (int32_t)(ch->vol[1] * 2);
    }
    k->last_a = out_a;
    k->last_b = out_b;
}

void k007232_render_stereo(K007232 *k, const uint8_t *rom, uint32_t rom_size,
                           double clock_hz, double out_rate,
                           float *out_l, float *out_r) {
    double step_rate = clock_hz / 128.0;
    if (out_rate < 8000.0) out_rate = 8000.0;
    k->accum += step_rate / out_rate;
    while (k->accum >= 1.0) {
        k->accum -= 1.0;
        k_step_one(k, rom, rom_size);
    }
    /* Match MAME crimfght.cpp: both ch0 & ch1 route to L and R at 0.20 */
    float mono = 0.20f * ((float)(k->last_a + k->last_b) / 32768.0f);
    *out_l = mono;
    *out_r = mono;
}

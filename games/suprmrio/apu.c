#include "apu.h"

#include <stdio.h>
#include <string.h>

/* Exact Ricoh RP2A03 NTSC clock: 21.477272727 MHz / 12 = 1,789,772.727 Hz */
#define SUPRMRIO_CPU_CLOCK_HZ   (21477272.727272 / 12.0)
#define SUPRMRIO_CYC_PER_SAMPLE (SUPRMRIO_CPU_CLOCK_HZ / (double)SUPRMRIO_AUDIO_RATE)

static const uint8_t s_length_tbl[32] = {
    10, 254, 20,  2, 40,  4, 80,  6, 160,  8, 60, 10, 14, 12, 26, 14,
    12,  16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30
};

static const uint8_t s_duty_tbl[4][8] = {
    { 0, 1, 0, 0, 0, 0, 0, 0 },
    { 0, 1, 1, 0, 0, 0, 0, 0 },
    { 0, 1, 1, 1, 1, 0, 0, 0 },
    { 1, 0, 0, 1, 1, 1, 1, 1 },
};

static const uint8_t s_tri_tbl[32] = {
    15, 14, 13, 12, 11, 10,  9,  8,  7,  6,  5,  4,  3,  2,  1,  0,
     0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15
};

static const uint16_t s_noise_period[16] = {
    4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068
};

static const uint16_t s_dmc_rate[16] = {
    428, 380, 340, 320, 286, 254, 226, 214, 190, 160, 142, 128, 106, 84, 72, 54
};

static SuprmrioApu *g_apu_ctx = NULL;

void suprmrio_apu_bind(SuprmrioApu *a) {
    g_apu_ctx = a;
}

static uint16_t pulse_target_period(const ApuPulse *p, int ch) {
    uint16_t change = (uint16_t)(p->timer_period >> p->sweep_shift);
    if (p->sweep_negate) {
        int32_t res = (int32_t)p->timer_period - (int32_t)change - (ch == 0 ? 1 : 0);
        return (res < 0) ? 0u : (uint16_t)res;
    }
    return (uint16_t)(p->timer_period + change);
}

static void clock_envelope(uint8_t *start, uint8_t *div, uint8_t *decay,
                           uint8_t period, uint8_t loop) {
    if (*start) {
        *start = 0u;
        *decay = 15u;
        *div = period;
    } else if (*div == 0u) {
        *div = period;
        if (*decay > 0u) {
            (*decay)--;
        } else if (loop) {
            *decay = 15u;
        }
    } else {
        (*div)--;
    }
}

static void clock_quarter_frame(SuprmrioApu *a) {
    clock_envelope(&a->st.pulse[0].env_start, &a->st.pulse[0].env_div,
                   &a->st.pulse[0].env_decay, a->st.pulse[0].vol_period, a->st.pulse[0].length_halt);
    clock_envelope(&a->st.pulse[1].env_start, &a->st.pulse[1].env_div,
                   &a->st.pulse[1].env_decay, a->st.pulse[1].vol_period, a->st.pulse[1].length_halt);
    clock_envelope(&a->st.noise.env_start, &a->st.noise.env_div,
                   &a->st.noise.env_decay, a->st.noise.vol_period, a->st.noise.length_halt);

    if (a->st.tri.lin_reload_flag) {
        a->st.tri.lin_counter = a->st.tri.lin_reload_val;
    } else if (a->st.tri.lin_counter > 0u) {
        a->st.tri.lin_counter--;
    }
    if (!a->st.tri.ctrl_halt) {
        a->st.tri.lin_reload_flag = 0u;
    }
}

static void clock_half_frame(SuprmrioApu *a) {
    for (int ch = 0; ch < 2; ch++) {
        ApuPulse *p = &a->st.pulse[ch];
        if (!p->length_halt && p->len_counter > 0u) p->len_counter--;
        uint16_t tgt = pulse_target_period(p, ch);
        int muted = (p->timer_period < 8u || tgt > 0x7FFu);
        if (p->sweep_div == 0u && p->sweep_enable && p->sweep_shift > 0u && !muted) {
            p->timer_period = tgt;
        }
        if (p->sweep_div == 0u || p->sweep_reload) {
            p->sweep_div = p->sweep_period;
            p->sweep_reload = 0u;
        } else {
            p->sweep_div--;
        }
    }
    if (!a->st.tri.ctrl_halt && a->st.tri.len_counter > 0u) a->st.tri.len_counter--;
    if (!a->st.noise.length_halt && a->st.noise.len_counter > 0u) a->st.noise.len_counter--;
}

static void dmc_fill_buf(SuprmrioApu *a) {
    ApuDmc *d = &a->st.dmc;
    if (d->buf_full || d->bytes_remain == 0u) return;
    if (a->prg_rom && d->cur_addr >= 0x8000u) {
        d->sample_buf = a->prg_rom[d->cur_addr - 0x8000u];
    } else {
        d->sample_buf = 0xAAu;
    }
    d->buf_full = 1u;
    d->cur_addr = (uint16_t)((d->cur_addr == 0xFFFFu) ? 0x8000u : (d->cur_addr + 1u));
    d->bytes_remain--;
    if (d->bytes_remain == 0u && d->loop) {
        d->cur_addr = d->sample_addr;
        d->bytes_remain = d->sample_len;
    }
}

static void step_cpu_cycle(SuprmrioApu *a) {
    /* Frame counter */
    a->st.frame_cyc++;
    if (a->st.frame_mode == 0u) {
        switch (a->st.frame_cyc) {
            case 7457:  clock_quarter_frame(a); break;
            case 14913: clock_quarter_frame(a); clock_half_frame(a); break;
            case 22371: clock_quarter_frame(a); break;
            case 29829: clock_quarter_frame(a); clock_half_frame(a); a->st.frame_cyc = 0u; break;
            default: break;
        }
    } else {
        switch (a->st.frame_cyc) {
            case 7457:  clock_quarter_frame(a); break;
            case 14913: clock_quarter_frame(a); clock_half_frame(a); break;
            case 22371: clock_quarter_frame(a); break;
            case 37281: clock_quarter_frame(a); clock_half_frame(a); a->st.frame_cyc = 0u; break;
            default: break;
        }
    }

    /* Triangle timer clocks every CPU cycle */
    ApuTriangle *t = &a->st.tri;
    if (t->timer_val == 0u) {
        t->timer_val = t->timer_period;
        if (t->len_counter > 0u && t->lin_counter > 0u && t->timer_period >= 2u) {
            t->seq_pos = (uint8_t)((t->seq_pos + 1u) & 31u);
        }
    } else {
        t->timer_val--;
    }

    /* Pulse, Noise, DMC clock every 2 CPU cycles (APU clock) */
    a->st.odd_cycle ^= 1u;
    if (a->st.odd_cycle) {
        for (int ch = 0; ch < 2; ch++) {
            ApuPulse *p = &a->st.pulse[ch];
            if (p->timer_val == 0u) {
                p->timer_val = p->timer_period;
                p->seq_pos = (uint8_t)((p->seq_pos + 1u) & 7u);
            } else {
                p->timer_val--;
            }
        }

        ApuNoise *n = &a->st.noise;
        if (n->timer_val == 0u) {
            n->timer_val = n->timer_period;
            uint16_t tap = n->mode ? ((n->lfsr >> 6) & 1u) : ((n->lfsr >> 1) & 1u);
            uint16_t fb = (uint16_t)((n->lfsr & 1u) ^ tap);
            n->lfsr = (uint16_t)((n->lfsr >> 1) | (fb << 14));
        } else {
            n->timer_val--;
        }

        ApuDmc *d = &a->st.dmc;
        dmc_fill_buf(a);
        if (d->timer_val == 0u) {
            d->timer_val = d->timer_period;
            if (!d->silence) {
                if (d->shift_reg & 1u) {
                    if (d->output_level <= 125u) d->output_level = (uint8_t)(d->output_level + 2u);
                } else {
                    if (d->output_level >= 2u)   d->output_level = (uint8_t)(d->output_level - 2u);
                }
                d->shift_reg >>= 1;
            }
            if (d->bits_remain == 0u) {
                d->bits_remain = 8u;
                if (d->buf_full) {
                    d->shift_reg = d->sample_buf;
                    d->buf_full = 0u;
                    d->silence = 0u;
                    dmc_fill_buf(a);
                } else {
                    d->silence = 1u;
                }
            } else {
                d->bits_remain--;
            }
        } else {
            d->timer_val--;
        }
    }
}

static float mix_sample(const SuprmrioApu *a) {
    int p_out[2] = { 0, 0 };
    for (int ch = 0; ch < 2; ch++) {
        const ApuPulse *p = &a->st.pulse[ch];
        if (!p->enabled || p->len_counter == 0u) continue;
        if (p->timer_period < 8u || pulse_target_period(p, ch) > 0x7FFu) continue;
        if (s_duty_tbl[p->duty][p->seq_pos]) {
            p_out[ch] = p->const_vol ? p->vol_period : p->env_decay;
        }
    }

    int t_out = (a->st.tri.timer_period >= 2u) ? s_tri_tbl[a->st.tri.seq_pos] : 0;

    int n_out = 0;
    if (a->st.noise.enabled && a->st.noise.len_counter > 0u && !(a->st.noise.lfsr & 1u)) {
        n_out = a->st.noise.const_vol ? a->st.noise.vol_period : a->st.noise.env_decay;
    }

    int d_out = a->st.dmc.output_level;

    int psum = p_out[0] + p_out[1];
    float pulse_mix = psum ? (95.88f / (8128.0f / (float)psum + 100.0f)) : 0.0f;
    float tnd_sum = (float)t_out / 8227.0f + (float)n_out / 12241.0f + (float)d_out / 22638.0f;
    float tnd_mix = (tnd_sum > 0.0f) ? (159.79f / (1.0f / tnd_sum + 100.0f)) : 0.0f;
    return (pulse_mix + tnd_mix) * 0.85f;
}

static void emit_sample(SuprmrioApu *a, float raw) {
    float y = raw - a->st.hp_prev_x + 0.997f * a->st.hp_prev_y;
    a->st.hp_prev_x = raw;
    a->st.hp_prev_y = y;

    float scaled = y * 32768.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) a->peak_sample = mag;
    a->samples_generated++;

    if (!a->muted && a->pcm_count < SUPRMRIO_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

void suprmrio_apu_reset(SuprmrioApu *a, const uint8_t *prg_rom) {
    memset(&a->st, 0, sizeof(a->st));
    a->prg_rom = prg_rom;
    a->st.noise.lfsr = 1u;
    a->st.dmc.silence = 1u;
    a->st.dmc.bits_remain = 8u;
    a->st.dmc.timer_period = (uint16_t)(s_dmc_rate[0] >> 1);
    a->enabled = 1;
    if (a->speed_ratio < 0.85 || a->speed_ratio > 1.15) {
        a->speed_ratio = 1.0;
    }
    a->drc_ratio = 1.0;
    a->reg_writes = 0u;
    a->samples_generated = 0u;
    a->peak_sample = 0;
    suprmrio_apu_clear_buffers_ctx(a);
}

void suprmrio_apu_catchup_ctx(SuprmrioApu *a, uint64_t cpu_cycles) {
    if (!a || !a->enabled || cpu_cycles <= a->st.last_cpu_cycles) return;
    uint64_t dt = cpu_cycles - a->st.last_cpu_cycles;
    a->st.last_cpu_cycles = cpu_cycles;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = SUPRMRIO_CYC_PER_SAMPLE * spd * ratio;

    for (uint64_t i = 0; i < dt; i++) {
        step_cpu_cycle(a);
        a->st.sample_accum += 1.0;
        if (a->st.sample_accum >= cyc_per_samp) {
            a->st.sample_accum -= cyc_per_samp;
            emit_sample(a, mix_sample(a));
        }
    }
}

uint8_t suprmrio_apu_read(SuprmrioApu *a, uint64_t cpu_cycles, uint16_t addr) {
    suprmrio_apu_catchup_ctx(a, cpu_cycles);
    if (addr == 0x4015u) {
        uint8_t s = 0u;
        if (a->st.pulse[0].len_counter > 0u) s |= 0x01u;
        if (a->st.pulse[1].len_counter > 0u) s |= 0x02u;
        if (a->st.tri.len_counter > 0u)      s |= 0x04u;
        if (a->st.noise.len_counter > 0u)    s |= 0x08u;
        if (a->st.dmc.bytes_remain > 0u)     s |= 0x10u;
        return s;
    }
    return 0xFFu;
}

void suprmrio_apu_write(SuprmrioApu *a, uint64_t cpu_cycles, uint16_t addr, uint8_t val) {
    suprmrio_apu_catchup_ctx(a, cpu_cycles);
    a->reg_writes++;

    if (addr >= 0x4000u && addr <= 0x4007u) {
        int ch = (addr >= 0x4004u) ? 1 : 0;
        ApuPulse *p = &a->st.pulse[ch];
        switch (addr & 3u) {
            case 0:
                p->duty        = (uint8_t)((val >> 6) & 3u);
                p->length_halt = (uint8_t)((val >> 5) & 1u);
                p->const_vol   = (uint8_t)((val >> 4) & 1u);
                p->vol_period  = (uint8_t)(val & 0x0Fu);
                break;
            case 1:
                p->sweep_enable = (uint8_t)((val >> 7) & 1u);
                p->sweep_period = (uint8_t)((val >> 4) & 7u);
                p->sweep_negate = (uint8_t)((val >> 3) & 1u);
                p->sweep_shift  = (uint8_t)(val & 7u);
                p->sweep_reload = 1u;
                break;
            case 2:
                p->timer_period = (uint16_t)((p->timer_period & 0x0700u) | val);
                break;
            case 3:
                p->timer_period = (uint16_t)((p->timer_period & 0x00FFu) | (((uint16_t)(val & 7u)) << 8));
                if (p->enabled) p->len_counter = s_length_tbl[(val >> 3) & 0x1Fu];
                p->seq_pos = 0u;
                p->env_start = 1u;
                break;
        }
        return;
    }

    switch (addr) {
        case 0x4008u:
            a->st.tri.ctrl_halt      = (uint8_t)((val >> 7) & 1u);
            a->st.tri.lin_reload_val = (uint8_t)(val & 0x7Fu);
            break;
        case 0x400Au:
            a->st.tri.timer_period = (uint16_t)((a->st.tri.timer_period & 0x0700u) | val);
            break;
        case 0x400Bu:
            a->st.tri.timer_period = (uint16_t)((a->st.tri.timer_period & 0x00FFu) | (((uint16_t)(val & 7u)) << 8));
            if (a->st.tri.enabled) a->st.tri.len_counter = s_length_tbl[(val >> 3) & 0x1Fu];
            a->st.tri.lin_reload_flag = 1u;
            break;

        case 0x400Cu:
            a->st.noise.length_halt = (uint8_t)((val >> 5) & 1u);
            a->st.noise.const_vol   = (uint8_t)((val >> 4) & 1u);
            a->st.noise.vol_period  = (uint8_t)(val & 0x0Fu);
            break;
        case 0x400Eu:
            a->st.noise.mode         = (uint8_t)((val >> 7) & 1u);
            a->st.noise.timer_period = (uint16_t)(s_noise_period[val & 0x0Fu] >> 1);
            break;
        case 0x400Fu:
            if (a->st.noise.enabled) a->st.noise.len_counter = s_length_tbl[(val >> 3) & 0x1Fu];
            a->st.noise.env_start = 1u;
            break;

        case 0x4010u:
            a->st.dmc.loop         = (uint8_t)((val >> 6) & 1u);
            a->st.dmc.timer_period = (uint16_t)(s_dmc_rate[val & 0x0Fu] >> 1);
            break;
        case 0x4011u:
            a->st.dmc.output_level = (uint8_t)(val & 0x7Fu);
            break;
        case 0x4012u:
            a->st.dmc.sample_addr = (uint16_t)(0xC000u | ((uint16_t)val << 6));
            break;
        case 0x4013u:
            a->st.dmc.sample_len = (uint16_t)(((uint16_t)val << 4) | 1u);
            break;

        case 0x4015u:
            a->st.pulse[0].enabled = (val & 0x01u) ? 1u : 0u;
            a->st.pulse[1].enabled = (val & 0x02u) ? 1u : 0u;
            a->st.tri.enabled      = (val & 0x04u) ? 1u : 0u;
            a->st.noise.enabled    = (val & 0x08u) ? 1u : 0u;
            a->st.dmc.enabled      = (val & 0x10u) ? 1u : 0u;
            if (!a->st.pulse[0].enabled) a->st.pulse[0].len_counter = 0u;
            if (!a->st.pulse[1].enabled) a->st.pulse[1].len_counter = 0u;
            if (!a->st.tri.enabled)      a->st.tri.len_counter = 0u;
            if (!a->st.noise.enabled)    a->st.noise.len_counter = 0u;
            if (!a->st.dmc.enabled) {
                a->st.dmc.bytes_remain = 0u;
            } else if (a->st.dmc.bytes_remain == 0u) {
                a->st.dmc.cur_addr = a->st.dmc.sample_addr;
                a->st.dmc.bytes_remain = a->st.dmc.sample_len;
                dmc_fill_buf(a);
            }
            break;

        case 0x4017u:
            a->st.frame_mode = (val & 0x80u) ? 1u : 0u;
            a->st.frame_cyc = 0u;
            if (a->st.frame_mode) {
                clock_quarter_frame(a);
                clock_half_frame(a);
            }
            break;

        default:
            break;
    }
}

void suprmrio_apu_save(const SuprmrioApu *a, SuprmrioApuSave *out) {
    *out = a->st;
}

void suprmrio_apu_restore(SuprmrioApu *a, const SuprmrioApuSave *in, const uint8_t *prg_rom) {
    a->st = *in;
    a->prg_rom = prg_rom;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    suprmrio_apu_clear_buffers_ctx(a);
}

#ifdef _WIN32
int suprmrio_apu_open_waveout(SuprmrioApu *a) {
    if (a->waveout_open) return 1;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = SUPRMRIO_AUDIO_RATE;
    wfx.wBitsPerSample  = 16;
    wfx.nBlockAlign     = (WORD)(wfx.nChannels * (wfx.wBitsPerSample / 8));
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

    MMRESULT res = waveOutOpen(&a->hwo, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL);
    if (res != MMSYSERR_NOERROR) {
        fprintf(stderr, "[WARN] Could not open waveOut (err=%u); running without audio.\n", (unsigned)res);
        return 0;
    }
    memset(a->whdr, 0, sizeof(a->whdr));
    memset(a->wbuf, 0, sizeof(a->wbuf));
    for (int i = 0; i < SUPRMRIO_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(SUPRMRIO_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void suprmrio_apu_close_waveout(SuprmrioApu *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < SUPRMRIO_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void suprmrio_apu_clear_buffers_ctx(SuprmrioApu *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < SUPRMRIO_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void suprmrio_apu_submit_ctx(SuprmrioApu *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < SUPRMRIO_WAVEOUT_BUFS; i++) {
        if ((a->whdr[i].dwFlags & WHDR_DONE) == 0) queued++;
    }
    if (queued == 0) {
        const int pre_samples = 740;
        for (int p = 0; p < 2; p++) {
            WAVEHDR *hdr = &a->whdr[a->wpos];
            if ((hdr->dwFlags & WHDR_DONE) == 0) break;
            memset(a->wbuf[a->wpos], 0, (size_t)pre_samples * 2 * sizeof(int16_t));
            hdr->dwBufferLength = (DWORD)((size_t)pre_samples * 2 * sizeof(int16_t));
            hdr->dwFlags &= ~WHDR_DONE;
            waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
            a->wpos = (a->wpos + 1) % SUPRMRIO_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > SUPRMRIO_WAVEOUT_SAMPLES) ? SUPRMRIO_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % SUPRMRIO_WAVEOUT_BUFS;
        offset += chunk;
        remain -= chunk;
        queued++;
    }
    int err = queued - 3;
    if (err < -3) err = -3;
    if (err > 3) err = 3;
    a->drc_ratio = 1.0 + 0.002 * (double)err;
    a->pcm_count = 0;
}
#else
int  suprmrio_apu_open_waveout(SuprmrioApu *a) { (void)a; return 0; }
void suprmrio_apu_close_waveout(SuprmrioApu *a) { (void)a; }
void suprmrio_apu_clear_buffers_ctx(SuprmrioApu *a) { a->pcm_count = 0; }
void suprmrio_apu_submit_ctx(SuprmrioApu *a) { a->pcm_count = 0; }
#endif

/* Driver-level global wrappers */
int  suprmrio_apu_open(void)            { return g_apu_ctx ? suprmrio_apu_open_waveout(g_apu_ctx) : 0; }
void suprmrio_apu_close(void)           { if (g_apu_ctx) suprmrio_apu_close_waveout(g_apu_ctx); }
void suprmrio_apu_set_muted(int muted)  { if (g_apu_ctx) g_apu_ctx->muted = muted ? 1 : 0; }
int  suprmrio_apu_is_muted(void)        { return g_apu_ctx ? g_apu_ctx->muted : 1; }
void suprmrio_apu_clear_buffers(void)   { if (g_apu_ctx) suprmrio_apu_clear_buffers_ctx(g_apu_ctx); }
void suprmrio_apu_catchup(uint64_t cyc) { if (g_apu_ctx) suprmrio_apu_catchup_ctx(g_apu_ctx, cyc); }
void suprmrio_apu_submit(void)          { if (g_apu_ctx) suprmrio_apu_submit_ctx(g_apu_ctx); }
void suprmrio_apu_set_speed(double r) {
    if (!g_apu_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_apu_ctx->speed_ratio = r;
}

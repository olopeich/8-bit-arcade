#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Clean-room Galaxian discrete custom audio simulator (BSD-3-Clause).
 * Exact physical circuit model of MAME src/mame/galaxian/galaxian_a.cpp.
 *
 * Clocks:
 *   Main Z80    = 18,432,000 / 6     = 3,072,000 Hz
 *   SOUND_CLOCK = 18,432,000 / 12    = 1,536,000 Hz
 *   RNG_RATE/100 = (18.432M/3*2)/100 =   122,880 Hz
 *   2V latch    = 60 * 264 / 2       =     7,920 Hz
 */
#define GAL_MAIN_CLOCK_HZ   3072000.0
#define GAL_SOUND_CLOCK_HZ  1536000.0
#define GAL_LFSR_CLOCK_HZ   122880.0
#define GAL_NOISE_LATCH_HZ  7920.0
#define GAL_CYC_PER_SAMPLE  (GAL_MAIN_CLOCK_HZ / (double)GALAXIAN_AUDIO_RATE)
#define GAL_DT              (1.0 / (double)GALAXIAN_AUDIO_RATE)

#define GAL_TTL_OUT         4.0
#define GAL_V_POS           5.0
#define GAL_V_TRIG          (5.0 / 3.0)
#define GAL_V_THRESH        (10.0 / 3.0)

/* Precomputed circuit constants */
static double s_bg_dac[16];
static double s_bg_cv_mult;
static double s_bg_cv_add;
static double s_exp_c20;
static double s_exp_hit;
static double s_bp_b0, s_bp_b2, s_bp_a1, s_bp_a2;
static double s_exp_c28;
static double s_fire_cv_rp;
static double s_exp_c25;
static double s_exp_c26;
static double s_exp_c46;
static double s_inv_r_final;
static int    s_const_ready = 0;

static GalaxianAudio *g_audio_ctx = NULL;

static inline double rc_exp(double tau) {
    return 1.0 - exp(-GAL_DT / tau);
}

static void init_constants(void) {
    if (s_const_ready) return;

    const double pi = 3.14159265358979323846;
    const double fs = (double)GALAXIAN_AUDIO_RATE;

    /* 1. 4-bit R-ladder DAC (galaxian_bck_dac: R18, R17, R16, R15, R20=15k@4.4V, R19=330k) */
    static const double r_lad[4] = { 1000e3, 470e3, 220e3, 100e3 };
    const double r_bias = 15e3;
    const double v_bias = 4.4;
    const double r_gnd  = 330e3;
    double inv_rt = (1.0 / r_bias) + (1.0 / r_gnd);
    for (int b = 0; b < 4; b++) {
        inv_rt += 1.0 / r_lad[b];
    }
    double r_tot = 1.0 / inv_rt;
    double i_bias = v_bias / r_bias;
    for (int val = 0; val < 16; val++) {
        double i_tot = i_bias;
        for (int b = 0; b < 4; b++) {
            if (val & (1 << b)) {
                i_tot += GAL_TTL_OUT / r_lad[b];
            }
        }
        s_bg_dac[val] = i_tot * r_tot;
    }

    /* 2. Background op-amp mult/add (R31=47k, R32=47k, R33=10k) */
    const double r31 = 47e3, r32 = 47e3, r33 = 10e3;
    double rp_bg = 1.0 / ((1.0 / r31) + (1.0 / r32) + (1.0 / r33));
    s_bg_cv_mult = r33 / rp_bg;
    s_bg_cv_add  = -GAL_V_POS * (r33 / r31);

    /* 3. Background mixer C20 low-pass (R24=R27=R30=10k -> R_par=3333.33, C20=0.1uF) */
    s_exp_c20 = rc_exp((10e3 / 3.0) * 0.1e-6);

    /* 4. HIT RCDISC5 (R35+R36=172k, C21=2.2uF) */
    s_exp_hit = rc_exp(172e3 * 2.2e-6);

    /* 5. HIT op-amp bandpass (DISC_OP_AMP_FILTER_IS_BAND_PASS_1M, bilinear pre-warped) */
    const double r35 = 150e3, r36 = 22e3, r37 = 470e3;
    const double c22 = 0.01e-6, c23 = 0.01e-6;
    double r_hit_tot = 1.0 / ((1.0 / r35) + (1.0 / r36));
    double fc = 1.0 / (2.0 * pi * sqrt(r_hit_tot * r37 * c22 * c23));
    double d  = (c22 + c23) / sqrt((r37 / r_hit_tot) * c22 * c23);
    /* True MFB passband gain: input divider (r_hit_tot / r35) cancels r_hit_tot in -(r37 / r_hit_tot) */
    double gain = -(r37 / r35) * (c23 / (c22 + c23));
    double wc = 2.0 * fs * tan(pi * fc / fs);
    double wc2 = wc * wc;
    double k = 2.0 * fs;
    double k2 = k * k;
    double den = k2 + d * wc * k + wc2;
    s_bp_a1 = 2.0 * (-k2 + wc2) / den;
    s_bp_a2 = (k2 - d * wc * k + wc2) / den;
    s_bp_b0 = gain * ((d * wc * k) / den);
    s_bp_b2 = -s_bp_b0;

    /* 6. FIRE RC filter C28 (R47=2.2k, C28=47uF), CV mix (R46=10k, R48=2.2k), C25 (R41=100k, C25=1uF) */
    s_exp_c28    = rc_exp(2.2e3 * 47e-6);
    s_fire_cv_rp = 1.0 / ((1.0 / 10e3) + (1.0 / 2.2e3));
    s_exp_c25    = rc_exp(100e3 * 1e-6);

    /* 7. Final mixer C26 HPF (R43=2.2k || R91=10k, C26=0.01uF) & C46 output cap (100k * 0.1uF) */
    double r_c26 = 1.0 / ((1.0 / 2.2e3) + (1.0 / 10e3));
    s_exp_c26 = rc_exp(r_c26 * 0.01e-6);
    s_exp_c46 = rc_exp(100e3 * 0.1e-6);

    /* 8. Final resistor mixer denominator (R34=5.1k, R40=1.32k, R43=2.2k, R91=10k) */
    s_inv_r_final = (1.0 / 5.1e3) + (1.0 / 1.32e3) + (1.0 / 2.2e3) + (1.0 / 10e3);

    s_const_ready = 1;
}

void galaxian_audio_bind(GalaxianAudio *a) {
    g_audio_ctx = a;
}

void galaxian_audio_reset(GalaxianAudio *a) {
    init_constants();
    memset(&a->st, 0, sizeof(a->st));
    a->st.lfsr        = 0u;
    a->st.pitch_reg   = 0xFFu;
    a->st.lfo_vcap    = GAL_V_TRIG;
    a->st.bg_ff[0]    = 1u;
    a->st.bg_ff[1]    = 1u;
    a->st.bg_ff[2]    = 1u;
    a->st.fire_vc28   = GAL_TTL_OUT;
    a->st.fire_555_ff = 1u;
    a->st.out_vc46    = (2.0 / 1.32e3) / s_inv_r_final;
    a->enabled        = 1;
    a->speed_ratio    = 1.0;
    a->pcm_count      = 0;
    a->drc_ratio      = 1.0;
    a->reg_writes     = 0u;
    a->samples_generated = 0u;
    a->peak_sample    = 0;
    galaxian_audio_clear_buffers_ctx(a);
}

static inline double clamp_ratio(double r) {
    if (r < 0.0) return 0.0;
    if (r > 0.999999999) return 0.999999999;
    return r;
}

static double step_555_astable_cv(double *vcap, uint8_t *ff, int enable,
                                  double t_chg, double t_dis, double cv,
                                  double v_out_high, int energy_out, double dt) {
    if (!enable) {
        *ff = 1u;
        *vcap = 0.0;
        return 0.0;
    }
    if (cv < 0.25) {
        return energy_out ? (*ff ? v_out_high : 0.0) : (double)(*ff);
    }

    double thresh = cv;
    double trig   = cv * 0.5;
    double vc     = *vcap;
    uint8_t f     = *ff;

    if (vc >= thresh) {
        f = 0u;
    } else if (vc <= trig) {
        f = 1u;
    }

    double rem = dt;
    double x_time = 0.0;
    for (int iter = 0; iter < 16 && rem > 0.0; iter++) {
        if (f) {
            double e = 1.0 - exp(-rem / t_chg);
            double span = GAL_V_POS - vc;
            double v_next = vc + span * e;
            rem = 0.0;
            if (v_next >= thresh) {
                if (span > 1e-12) {
                    double ratio = clamp_ratio((v_next - thresh) / span);
                    rem = t_chg * log(1.0 / (1.0 - ratio));
                }
                x_time = rem;
                v_next = thresh;
                f = 0u;
            }
            vc = v_next;
        } else {
            double e = 1.0 - exp(-rem / t_dis);
            double v_next = vc - vc * e;
            rem = 0.0;
            if (v_next <= trig) {
                if (vc > 1e-12) {
                    double ratio = clamp_ratio((trig - v_next) / vc);
                    rem = t_dis * log(1.0 / (1.0 - ratio));
                }
                x_time = rem;
                v_next = trig;
                f = 1u;
            }
            vc = v_next;
        }
    }

    *vcap = vc;
    *ff = f;

    if (energy_out) {
        double x = x_time / dt;
        if (x == 0.0) x = 1.0;
        return v_out_high * (f ? x : (1.0 - x));
    }
    return (double)f;
}

static double synthesize_sample(GalaxianAudioSave *s, double dt) {
    /* A. 17-bit LFSR noise (122.88 kHz) latched at 2V (7.92 kHz) */
    s->lfsr_phase += GAL_LFSR_CLOCK_HZ * dt;
    while (s->lfsr_phase >= 1.0) {
        s->lfsr_phase -= 1.0;
        uint32_t f0 = ((s->lfsr >> 4) ^ ~(s->lfsr >> 16)) & 1u;
        s->lfsr = ((s->lfsr << 1) | f0) & 0x1FFFFu;
        s->lfsr_out = (uint8_t)f0;
    }
    s->noise_phase += GAL_NOISE_LATCH_HZ * dt;
    while (s->noise_phase >= 1.0) {
        s->noise_phase -= 1.0;
        s->noise_latched = s->lfsr_out;
    }
    double v_noise = s->noise_latched ? GAL_TTL_OUT : 0.0;

    /* B. Background waves: 4-bit DAC -> 555_CC sawtooth LFO -> op-amp CV -> 3 x 555 VCOs */
    double v_dac = s_bg_dac[s->lfo_val & 0x0Fu];
    double v_lim = v_dac + 0.7;
    double i_chg = (GAL_V_POS - v_lim) / 100e3;
    if (i_chg < 0.0) i_chg = 0.0;

    double rem = dt;
    for (int iter = 0; iter < 8 && rem > 0.0; iter++) {
        if (i_chg == 0.0) {
            s->lfo_vcap -= s->lfo_vcap * (1.0 - exp(-rem / 10.0));
            rem = 0.0;
        } else {
            double v_next = s->lfo_vcap + (i_chg * rem) / 1e-6;
            if (v_next > v_lim) v_next = v_lim;
            rem = 0.0;
            if (v_next >= GAL_V_THRESH) {
                rem = 1e-6 * (v_next - GAL_V_THRESH) / i_chg;
                s->lfo_vcap = GAL_V_TRIG;
            } else {
                s->lfo_vcap = v_next;
            }
        }
    }

    double cv_bg = s->lfo_vcap * s_bg_cv_mult + s_bg_cv_add;
    if (cv_bg < 0.0) cv_bg = 0.0;
    if (cv_bg > 5.0) cv_bg = 5.0;

    double v115 = step_555_astable_cv(&s->bg_vcap[0], &s->bg_ff[0], s->fs_en[0],
                                      5.7e-3, 4.7e-3, cv_bg, 4.5, 1, dt);
    double v116 = step_555_astable_cv(&s->bg_vcap[1], &s->bg_ff[1], s->fs_en[1],
                                      4.3e-3, 3.3e-3, cv_bg, 4.5, 1, dt);
    double v117 = step_555_astable_cv(&s->bg_vcap[2], &s->bg_ff[2], s->fs_en[2],
                                      3.2e-3, 2.2e-3, cv_bg, 4.5, 1, dt);

    double v_bck_in = (v115 + v116 + v117) / 3.0;
    s->bg_vc20 += (v_bck_in - s->bg_vc20) * s_exp_c20;
    double v120 = s->bg_vc20;

    /* C. Pitch / diving / music generator: SOUND_CLOCK / (256 - pitch) -> 74LS393 */
    if (s->pitch_reg < 0xFFu) {
        double clk_hz = GAL_SOUND_CLOCK_HZ / (double)(256u - s->pitch_reg);
        s->pitch_accum += clk_hz * dt;
        if (s->pitch_accum >= 1.0) {
            uint32_t steps = (uint32_t)s->pitch_accum;
            s->pitch_accum -= (double)steps;
            s->pitch_cnt = (uint8_t)((s->pitch_cnt + steps) & 0x0Fu);
        }
    }
    double v_qa = (s->pitch_cnt & 0x01u) ? GAL_TTL_OUT : 0.0;
    double v_qc = (s->pitch_cnt & 0x04u) ? GAL_TTL_OUT : 0.0;
    double v_qd = (s->pitch_cnt & 0x08u) ? GAL_TTL_OUT : 0.0;

    /* D. HIT / explosion: RCDISC5 -> op-amp bandpass (NODE_155 -> NODE_157) */
    double u_hit = s->hit_en ? 3.3 : 0.0;
    double v155;
    if (s->noise_latched) {
        if (u_hit < s->hit_vcap) {
            s->hit_vcap += (u_hit - s->hit_vcap) * s_exp_hit;
        } else {
            s->hit_vcap = u_hit;
        }
        v155 = s->hit_vcap;
    } else {
        if (u_hit > s->hit_vcap) {
            s->hit_vcap = u_hit;
        }
        v155 = 0.0;
    }

    double v157 = -s_bp_a1 * s->hit_y1 - s_bp_a2 * s->hit_y2
                +  s_bp_b0 * v155 + s_bp_b2 * s->hit_x2 + 2.0;
    s->hit_x2 = s->hit_x1;
    s->hit_x1 = v155;
    s->hit_y2 = s->hit_y1;
    if (v157 > 3.5) v157 = 3.5;
    if (v157 < 0.0) v157 = 0.0;
    s->hit_y1 = v157 - 2.0;

    /* E. FIRE / laser: C28 RC filter -> mix with noise -> 555 CV VCO -> RCDISC5 (C25) */
    double v172 = s->fire_en ? 0.0 : GAL_TTL_OUT;
    s->fire_vc28 += (v172 - s->fire_vc28) * s_exp_c28;
    double cv_fire = (v_noise / 10e3 + s->fire_vc28 / 2.2e3) * s_fire_cv_rp;

    int fire_555 = (int)step_555_astable_cv(&s->fire_555_vcap, &s->fire_555_ff, 1,
                                            0.32e-3, 0.22e-3, cv_fire, 1.0, 0, dt);

    double u_fire = s->fire_en ? 3.3 : 0.0;
    double v182;
    if (fire_555) {
        if (u_fire < s->fire_vc25) {
            s->fire_vc25 += (u_fire - s->fire_vc25) * s_exp_c25;
        } else {
            s->fire_vc25 = u_fire;
        }
        v182 = s->fire_vc25;
    } else {
        if (u_fire > s->fire_vc25) {
            s->fire_vc25 = u_fire;
        }
        v182 = 0.0;
    }

    /* F. Exact Galaxian pre-mixer (NODE_279) & final mixer (NODE_280) + C26/C46 */
    double inv_r_pre = (1.0 / 33e3) + (1.0 / 22e3) + (1.0 / 5.1e3)
                     + (s->vol_en[0] ? (1.0 / 10e3) : 0.0)
                     + (s->vol_en[1] ? (1.0 / 15e3) : 0.0);
    double cur_pre = (v_qa / 33e3) + (v_qc / 22e3) + (v120 / 5.1e3)
                   + (s->vol_en[0] ? (v_qc / 10e3) : 0.0)
                   + (s->vol_en[1] ? (v_qd / 15e3) : 0.0);
    double v279 = cur_pre / inv_r_pre;

    s->fire_vc26 += (v182 - s->fire_vc26) * s_exp_c26;
    double v182_hp = v182 - s->fire_vc26;

    double v280 = ((v279 / 5.1e3) + (v157 / 1.32e3) + (v182_hp / 2.2e3)) / s_inv_r_final;

    s->out_vc46 += (v280 - s->out_vc46) * s_exp_c46;
    return v280 - s->out_vc46;
}

static void emit_sample(GalaxianAudio *a, double v_out) {
    double scaled = v_out * 32767.0;
    if (scaled > 32767.0)  scaled = 32767.0;
    if (scaled < -32768.0) scaled = -32768.0;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (!a->muted && a->pcm_count < GALAXIAN_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

void galaxian_audio_catchup_ctx(GalaxianAudio *a, uint64_t main_cyc) {
    if (!a || !a->enabled || main_cyc <= a->st.last_main_cyc) {
        return;
    }
    uint64_t dc = main_cyc - a->st.last_main_cyc;
    a->st.last_main_cyc = main_cyc;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = GAL_CYC_PER_SAMPLE * spd * ratio;

    a->st.sample_accum += (double)dc;
    while (a->st.sample_accum >= cyc_per_samp) {
        a->st.sample_accum -= cyc_per_samp;
        double v_out = synthesize_sample(&a->st, GAL_DT);
        emit_sample(a, v_out);
    }
}

void galaxian_audio_lfo_freq_w(GalaxianAudio *a, uint64_t main_cyc, uint8_t bit_idx, uint8_t val) {
    if (!a) return;
    galaxian_audio_catchup_ctx(a, main_cyc);
    uint8_t mask = (uint8_t)(1u << (bit_idx & 3u));
    a->st.lfo_val = (val & 1u) ? (uint8_t)(a->st.lfo_val | mask) : (uint8_t)(a->st.lfo_val & ~mask);
    a->reg_writes++;
}

void galaxian_audio_sound_w(GalaxianAudio *a, uint64_t main_cyc, uint8_t offset, uint8_t val) {
    if (!a) return;
    galaxian_audio_catchup_ctx(a, main_cyc);
    uint8_t b = val & 1u;
    switch (offset & 7u) {
        case 0: a->st.fs_en[0] = b; break;
        case 1: a->st.fs_en[1] = b; break;
        case 2: a->st.fs_en[2] = b; break;
        case 3: a->st.hit_en   = b; break;
        case 5: a->st.fire_en  = b; break;
        case 6: a->st.vol_en[0] = b; break;
        case 7: a->st.vol_en[1] = b; break;
        default: break;
    }
    a->reg_writes++;
}

void galaxian_audio_pitch_w(GalaxianAudio *a, uint64_t main_cyc, uint8_t val) {
    if (!a) return;
    galaxian_audio_catchup_ctx(a, main_cyc);
    a->st.pitch_reg = val;
    a->reg_writes++;
}

void galaxian_audio_save(const GalaxianAudio *a, GalaxianAudioSave *out) {
    *out = a->st;
}

void galaxian_audio_restore(GalaxianAudio *a, const GalaxianAudioSave *in) {
    init_constants();
    a->st = *in;
    if ((a->st.lfsr & 0x1FFFFu) == 0x1FFFFu) {
        a->st.lfsr = 0u;
    }
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    galaxian_audio_clear_buffers_ctx(a);
}

#ifdef _WIN32
int galaxian_audio_open_waveout(GalaxianAudio *a) {
    if (a->waveout_open) return 1;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = GALAXIAN_AUDIO_RATE;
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
    for (int i = 0; i < GALAXIAN_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(GALAXIAN_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void galaxian_audio_close_waveout(GalaxianAudio *a) {
    if (!a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < GALAXIAN_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

void galaxian_audio_clear_buffers_ctx(GalaxianAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < GALAXIAN_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void galaxian_audio_submit_ctx(GalaxianAudio *a) {
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < GALAXIAN_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % GALAXIAN_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > GALAXIAN_WAVEOUT_SAMPLES) ? GALAXIAN_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % GALAXIAN_WAVEOUT_BUFS;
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
int  galaxian_audio_open_waveout(GalaxianAudio *a) { (void)a; return 0; }
void galaxian_audio_close_waveout(GalaxianAudio *a) { (void)a; }
void galaxian_audio_clear_buffers_ctx(GalaxianAudio *a) { a->pcm_count = 0; }
void galaxian_audio_submit_ctx(GalaxianAudio *a) { a->pcm_count = 0; }
#endif

int  galaxian_audio_open(void)            { return g_audio_ctx ? galaxian_audio_open_waveout(g_audio_ctx) : 0; }
void galaxian_audio_close(void)           { if (g_audio_ctx) galaxian_audio_close_waveout(g_audio_ctx); }
void galaxian_audio_set_muted(int muted)  { if (g_audio_ctx) g_audio_ctx->muted = muted ? 1 : 0; }
int  galaxian_audio_is_muted(void)        { return g_audio_ctx ? g_audio_ctx->muted : 1; }
void galaxian_audio_clear_buffers(void)   { if (g_audio_ctx) galaxian_audio_clear_buffers_ctx(g_audio_ctx); }
void galaxian_audio_catchup(uint64_t cyc) { if (g_audio_ctx) galaxian_audio_catchup_ctx(g_audio_ctx, cyc); }
void galaxian_audio_submit(void)          { if (g_audio_ctx) galaxian_audio_submit_ctx(g_audio_ctx); }
void galaxian_audio_set_speed(double r) {
    if (!g_audio_ctx) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio_ctx->speed_ratio = r;
}

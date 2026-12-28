#include "audio.h"

#include <stdio.h>
#include <string.h>

#define ATETRIS_POKEY_CLOCK (14318181.0 / 8.0)

static AtetrisAudio *g_audio = NULL;

void atetris_audio_bind(AtetrisAudio *a) {
    g_audio = a;
}

void atetris_audio_reset(AtetrisAudio *a) {
    pokey_reset(&a->pokey[0]);
    pokey_reset(&a->pokey[1]);
    a->last_cpu_cycles   = 0u;
    a->sample_phase      = 0.0;
    a->acc0              = 0;
    a->acc1              = 0;
    a->acc_count         = 0u;
    a->hpf_x             = 0.0f;
    a->hpf_y             = 0.0f;
    a->pcm_count         = 0;
    a->drc_ratio         = 1.0;
    a->samples_generated = 0u;
    a->peak_sample       = 0;
    if (a->speed_ratio <= 0.1) a->speed_ratio = 1.0;
}

static void emit_sample(AtetrisAudio *a) {
    float s0 = (a->acc_count > 0u) ? ((float)a->acc0 / (float)a->acc_count) : (float)pokey_sample_linear(&a->pokey[0]);
    float s1 = (a->acc_count > 0u) ? ((float)a->acc1 / (float)a->acc_count) : (float)pokey_sample_linear(&a->pokey[1]);
    a->acc0      = 0;
    a->acc1      = 0;
    a->acc_count = 0u;

    /* Dual POKEY mono mix (MAME: 0.50 + 0.50) + DC-blocking HPF */
    float raw = 0.50f * s0 + 0.50f * s1;
    float y   = raw - a->hpf_x + 0.995f * a->hpf_y;
    a->hpf_x  = raw;
    a->hpf_y  = y;

    int32_t out = (int32_t)y;
    if (out > 32767)  out = 32767;
    if (out < -32768) out = -32768;
    int16_t s = (int16_t)out;

    int32_t mag = (s < 0) ? -out : out;
    if (mag > (int32_t)a->peak_sample) {
        a->peak_sample = (int16_t)((mag > 32767) ? 32767 : mag);
    }
    a->samples_generated++;

    if (a->enabled && a->pcm_count < ATETRIS_AUDIO_MAX_BUF) {
        a->pcm_buf[a->pcm_count * 2 + 0] = s;
        a->pcm_buf[a->pcm_count * 2 + 1] = s;
        a->pcm_count++;
    }
}

void atetris_audio_catchup(uint64_t cpu_cycles) {
    AtetrisAudio *a = g_audio;
    if (!a) return;
    if (cpu_cycles <= a->last_cpu_cycles) return;

    uint64_t remain = cpu_cycles - a->last_cpu_cycles;
    a->last_cpu_cycles = cpu_cycles;

    double eff_rate = (double)ATETRIS_AUDIO_RATE * (a->speed_ratio > 0.1 ? a->speed_ratio : 1.0) * a->drc_ratio;
    if (eff_rate < 8000.0) eff_rate = 8000.0;
    double cyc_per_sample = ATETRIS_POKEY_CLOCK / eff_rate;

    while (remain > 0u) {
        double need = cyc_per_sample - a->sample_phase;
        if (need <= 0.0) {
            emit_sample(a);
            a->sample_phase -= cyc_per_sample;
            if (a->sample_phase < 0.0) a->sample_phase = 0.0;
            continue;
        }
        uint64_t step = (uint64_t)need;
        if (step < 1u) step = 1u;
        if (step > remain) step = remain;
        if (step > 4096u) step = 4096u;

        a->acc0      += pokey_step_and_accum(&a->pokey[0], (uint32_t)step);
        a->acc1      += pokey_step_and_accum(&a->pokey[1], (uint32_t)step);
        a->acc_count += (uint32_t)step;
        a->sample_phase += (double)step;
        remain          -= step;

        if (a->sample_phase >= cyc_per_sample) {
            emit_sample(a);
            a->sample_phase -= cyc_per_sample;
            if (a->sample_phase < 0.0) a->sample_phase = 0.0;
        }
    }
}

uint8_t atetris_audio_read(AtetrisAudio *a, uint64_t cpu_cycles, int chip, uint8_t reg) {
    if ((reg & 0x0Fu) == 0x0Au) {
        /* Catch up before RANDOM so consecutive reads reflect exact LFSR timing */
        atetris_audio_catchup(cpu_cycles);
    }
    return pokey_read(&a->pokey[chip & 1], reg);
}

void atetris_audio_write(AtetrisAudio *a, uint64_t cpu_cycles, int chip, uint8_t reg, uint8_t val) {
    atetris_audio_catchup(cpu_cycles);
    pokey_write(&a->pokey[chip & 1], reg, val);
}

void atetris_audio_save(const AtetrisAudio *a, AtetrisAudioSave *out) {
    out->pokey[0]        = a->pokey[0];
    out->pokey[1]        = a->pokey[1];
    out->last_cpu_cycles = a->last_cpu_cycles;
    out->sample_phase    = a->sample_phase;
    out->acc0            = a->acc0;
    out->acc1            = a->acc1;
    out->acc_count       = a->acc_count;
    out->hpf_x           = a->hpf_x;
    out->hpf_y           = a->hpf_y;
}

void atetris_audio_restore(AtetrisAudio *a, const AtetrisAudioSave *in) {
    a->pokey[0]        = in->pokey[0];
    a->pokey[1]        = in->pokey[1];
    a->last_cpu_cycles = in->last_cpu_cycles;
    a->sample_phase    = in->sample_phase;
    a->acc0            = in->acc0;
    a->acc1            = in->acc1;
    a->acc_count       = in->acc_count;
    a->hpf_x           = in->hpf_x;
    a->hpf_y           = in->hpf_y;
    a->pcm_count       = 0;
    a->drc_ratio       = 1.0;
    atetris_audio_clear_buffers();
}

#ifdef _WIN32
int atetris_audio_open(void) {
    AtetrisAudio *a = g_audio;
    if (!a) return 0;
    if (a->waveout_open) return 1;

    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = ATETRIS_AUDIO_RATE;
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
    for (int i = 0; i < ATETRIS_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(ATETRIS_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos         = 0;
    a->waveout_open = 1;
    return 1;
}

void atetris_audio_close(void) {
    AtetrisAudio *a = g_audio;
    if (!a || !a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < ATETRIS_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo          = NULL;
    a->waveout_open = 0;
}

void atetris_audio_clear_buffers(void) {
    AtetrisAudio *a = g_audio;
    if (!a) return;
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < ATETRIS_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

void atetris_audio_submit(void) {
    AtetrisAudio *a = g_audio;
    if (!a) return;
    if (!a->waveout_open || a->muted || a->pcm_count <= 0) {
        a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < ATETRIS_WAVEOUT_BUFS; i++) {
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
            a->wpos = (a->wpos + 1) % ATETRIS_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > ATETRIS_WAVEOUT_SAMPLES) ? ATETRIS_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % ATETRIS_WAVEOUT_BUFS;
        offset += chunk;
        remain -= chunk;
        queued++;
    }
    int err = queued - 3;
    if (err < -3) err = -3;
    if (err > 3)  err = 3;
    a->drc_ratio = 1.0 + 0.002 * (double)err;
    a->pcm_count = 0;
}
#else
int  atetris_audio_open(void)          { return 0; }
void atetris_audio_close(void)         {}
void atetris_audio_clear_buffers(void) { if (g_audio) g_audio->pcm_count = 0; }
void atetris_audio_submit(void)        { if (g_audio) g_audio->pcm_count = 0; }
#endif

void atetris_audio_set_muted(int muted) {
    if (g_audio) g_audio->muted = muted ? 1 : 0;
}

int atetris_audio_is_muted(void) {
    return g_audio ? g_audio->muted : 0;
}

void atetris_audio_set_speed(double ratio) {
    if (g_audio && ratio > 0.1) g_audio->speed_ratio = ratio;
}

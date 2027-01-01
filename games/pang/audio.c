#include "audio.h"

#include <stdio.h>
#include <string.h>

/* Exact Pang audio clocks from MAME src/mame/capcom/mitchell.cpp:
 *   Main Z80   = 16 MHz / 2 = 8,000,000 Hz
 *   YM2413     = 16 MHz / 4 = 4,000,000 Hz (route gain 1.00)
 *   OKI M6295  = 16 MHz / 16 = 1,000,000 Hz, PIN7_HIGH (/132 => 7,575.76 Hz, route gain 0.30)
 */
#define PANG_MAIN_CLOCK_HZ   8000000.0
#define PANG_YM2413_CLOCK_HZ 4000000.0
#define PANG_OKI_CLOCK_HZ    1000000.0
#define PANG_CYC_PER_SAMPLE  (PANG_MAIN_CLOCK_HZ / (double)PANG_AUDIO_RATE)

#define PANG_YM_GAIN         0.90f
#define PANG_OKI_GAIN        0.45f
#define PANG_HP_R            0.998f

static PangAudio *g_audio = NULL;

void pang_audio_bind(PangAudio *a) {
    g_audio = a;
}

static int load_exact(const char *rom_dir, const char *name, uint8_t *dst, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", rom_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Failed to open audio ROM: %s\n", path);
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

static void write_u32_le(FILE *fp, uint32_t v) {
    uint8_t b[4] = {
        (uint8_t)(v & 0xFFu),
        (uint8_t)((v >> 8) & 0xFFu),
        (uint8_t)((v >> 16) & 0xFFu),
        (uint8_t)((v >> 24) & 0xFFu),
    };
    fwrite(b, 1, 4, fp);
}

static void write_u16_le(FILE *fp, uint16_t v) {
    uint8_t b[2] = {
        (uint8_t)(v & 0xFFu),
        (uint8_t)((v >> 8) & 0xFFu),
    };
    fwrite(b, 1, 2, fp);
}

int pang_audio_start_wav(PangAudio *a, const char *path) {
    if (!a || !path) return 0;
    pang_audio_stop_wav(a);
    FILE *fp = fopen(path, "wb");
    if (!fp) return 0;
    /* Placeholder 44-byte mono 16-bit PCM WAV header */
    fwrite("RIFF", 1, 4, fp);
    write_u32_le(fp, 0u);
    fwrite("WAVEfmt ", 1, 8, fp);
    write_u32_le(fp, 16u);
    write_u16_le(fp, 1u); /* PCM */
    write_u16_le(fp, 1u); /* Mono */
    write_u32_le(fp, (uint32_t)PANG_AUDIO_RATE);
    write_u32_le(fp, (uint32_t)(PANG_AUDIO_RATE * 2));
    write_u16_le(fp, 2u);
    write_u16_le(fp, 16u);
    fwrite("data", 1, 4, fp);
    write_u32_le(fp, 0u);
    a->wav_fp = fp;
    a->wav_samples = 0u;
    return 1;
}

void pang_audio_stop_wav(PangAudio *a) {
    if (!a || !a->wav_fp) return;
    uint32_t data_bytes = a->wav_samples * 2u;
    fseek(a->wav_fp, 4, SEEK_SET);
    write_u32_le(a->wav_fp, 36u + data_bytes);
    fseek(a->wav_fp, 40, SEEK_SET);
    write_u32_le(a->wav_fp, data_bytes);
    fclose(a->wav_fp);
    a->wav_fp = NULL;
}

static void emit_sample(PangAudio *a, float raw) {
    /* 1st-order DC-blocking high-pass filter */
    float y = raw - a->hp_prev_x + PANG_HP_R * a->hp_prev_y;
    a->hp_prev_x = raw;
    a->hp_prev_y = y;

    float scaled = y * 32768.0f;
    if (scaled > 32767.0f)  scaled = 32767.0f;
    if (scaled < -32768.0f) scaled = -32768.0f;
    int16_t s = (int16_t)scaled;

    int16_t mag = (s < 0) ? (int16_t)(-(int)s) : s;
    if (mag > a->peak_sample) {
        a->peak_sample = mag;
    }
    a->samples_generated++;

    if (a->wav_fp) {
        fwrite(&s, sizeof(int16_t), 1, a->wav_fp);
        a->wav_samples++;
    }

    if (!a->muted && a->pcm_count < PANG_AUDIO_MAX_BUF) {
        int idx = a->pcm_count * 2;
        a->pcm_buf[idx]     = s;
        a->pcm_buf[idx + 1] = s;
        a->pcm_count++;
    }
}

int pang_audio_load_roms(PangAudio *a, const char *rom_dir) {
    memset(a, 0, sizeof(*a));
    if (!load_exact(rom_dir, "pw_01.1d", a->oki_rom, 0x20000u)) {
        return 0;
    }
    ym2413_init_tables();
    okim6295_init_tables();
    a->speed_ratio = 1.0;
    a->drc_ratio = 1.0;
    /* Bind before win_main.c invokes audio_open() */
    pang_audio_bind(a);
    pang_audio_reset(a);
    return 1;
}

void pang_audio_reset(PangAudio *a) {
    if (!a) return;
    ym2413_reset(&a->ym);
    okim6295_reset(&a->oki, 1u); /* PIN7_HIGH (/132) */
    a->oki_bank = 0u;

    a->last_main_cycles = 0u;
    a->next_sample_cyc  = PANG_CYC_PER_SAMPLE;
    a->hp_prev_x        = 0.0f;
    a->hp_prev_y        = 0.0f;
    a->pcm_count        = 0;
    a->drc_ratio        = 1.0;

    a->ym_writes         = 0u;
    a->oki_writes        = 0u;
    a->samples_generated = 0u;
    a->peak_sample       = 0;
    pang_audio_clear_buffers();
}

void pang_audio_catchup_ctx(PangAudio *a, uint64_t main_cycles) {
    if (!a || main_cycles <= a->last_main_cycles) {
        return;
    }
    a->last_main_cycles = main_cycles;

    double ratio = (a->drc_ratio > 0.95 && a->drc_ratio < 1.05) ? a->drc_ratio : 1.0;
    double spd   = (a->speed_ratio >= 0.85 && a->speed_ratio <= 1.15) ? a->speed_ratio : 1.0;
    double cyc_per_samp = PANG_CYC_PER_SAMPLE * spd * ratio;
    double eff_out_rate = (double)PANG_AUDIO_RATE / ratio;

    const uint8_t *oki_bank_ptr = a->oki_rom + (uint32_t)(a->oki_bank & 1u) * PANG_OKI_BANK_SIZE;

    while (a->next_sample_cyc <= (double)main_cycles) {
        float fm  = ym2413_render_sample(&a->ym, PANG_YM2413_CLOCK_HZ, eff_out_rate);
        float oki = okim6295_render_sample(&a->oki, oki_bank_ptr, PANG_OKI_BANK_SIZE,
                                           PANG_OKI_CLOCK_HZ, eff_out_rate);
        emit_sample(a, fm * PANG_YM_GAIN + oki * PANG_OKI_GAIN);
        a->next_sample_cyc += cyc_per_samp;
    }
}

void pang_audio_ym_addr_w(PangAudio *a, uint64_t main_cycles, uint8_t addr) {
    if (!a) return;
    pang_audio_catchup_ctx(a, main_cycles);
    ym2413_write_addr(&a->ym, addr);
}

void pang_audio_ym_data_w(PangAudio *a, uint64_t main_cycles, uint8_t data) {
    if (!a) return;
    pang_audio_catchup_ctx(a, main_cycles);
    ym2413_write_data(&a->ym, data);
    a->ym_writes++;
}

void pang_audio_oki_w(PangAudio *a, uint64_t main_cycles, uint8_t data) {
    if (!a) return;
    pang_audio_catchup_ctx(a, main_cycles);
    const uint8_t *oki_bank_ptr = a->oki_rom + (uint32_t)(a->oki_bank & 1u) * PANG_OKI_BANK_SIZE;
    okim6295_write(&a->oki, data, oki_bank_ptr, PANG_OKI_BANK_SIZE);
    a->oki_writes++;
}

void pang_audio_set_oki_bank(PangAudio *a, uint64_t main_cycles, uint8_t bank) {
    if (!a) return;
    pang_audio_catchup_ctx(a, main_cycles);
    a->oki_bank = bank ? 1u : 0u;
}

void pang_audio_save(const PangAudio *a, PangAudioSave *out) {
    memset(out, 0, sizeof(*out));
    out->ym               = a->ym;
    out->oki              = a->oki;
    out->oki_bank         = a->oki_bank;
    out->last_main_cycles = a->last_main_cycles;
    out->next_sample_cyc  = a->next_sample_cyc;
    out->hp_prev_x        = a->hp_prev_x;
    out->hp_prev_y        = a->hp_prev_y;
}

void pang_audio_restore(PangAudio *a, const PangAudioSave *in) {
    a->ym               = in->ym;
    a->oki              = in->oki;
    a->oki_bank         = in->oki_bank;
    a->last_main_cycles = in->last_main_cycles;
    a->next_sample_cyc  = in->next_sample_cyc;
    a->hp_prev_x        = in->hp_prev_x;
    a->hp_prev_y        = in->hp_prev_y;
    a->pcm_count        = 0;
    a->drc_ratio        = 1.0;
    pang_audio_clear_buffers();
}

#ifdef _WIN32
static void clear_waveout(PangAudio *a) {
    a->pcm_count = 0;
    a->drc_ratio = 1.0;
    if (a->waveout_open) {
        waveOutReset(a->hwo);
        for (int i = 0; i < PANG_WAVEOUT_BUFS; i++) {
            a->whdr[i].dwFlags |= WHDR_DONE;
        }
        a->wpos = 0;
    }
}

int pang_audio_open(void) {
    PangAudio *a = g_audio;
    if (!a || a->waveout_open) {
        return a ? 1 : 0;
    }
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = PANG_AUDIO_RATE;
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
    for (int i = 0; i < PANG_WAVEOUT_BUFS; i++) {
        a->whdr[i].lpData         = (LPSTR)a->wbuf[i];
        a->whdr[i].dwBufferLength = (DWORD)(PANG_WAVEOUT_SAMPLES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
        a->whdr[i].dwFlags |= WHDR_DONE;
    }
    a->wpos = 0;
    a->waveout_open = 1;
    return 1;
}

void pang_audio_close(void) {
    PangAudio *a = g_audio;
    if (!a || !a->waveout_open) return;
    waveOutReset(a->hwo);
    for (int i = 0; i < PANG_WAVEOUT_BUFS; i++) {
        waveOutUnprepareHeader(a->hwo, &a->whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(a->hwo);
    a->hwo = NULL;
    a->waveout_open = 0;
}

int pang_audio_is_open(void) {
    return (g_audio && g_audio->waveout_open) ? 1 : 0;
}

void pang_audio_clear_buffers(void) {
    if (g_audio) clear_waveout(g_audio);
}

void pang_audio_submit(void) {
    PangAudio *a = g_audio;
    if (!a || !a->waveout_open || a->muted || a->pcm_count <= 0) {
        if (a) a->pcm_count = 0;
        return;
    }
    int queued = 0;
    for (int i = 0; i < PANG_WAVEOUT_BUFS; i++) {
        if ((a->whdr[i].dwFlags & WHDR_DONE) == 0) queued++;
    }
    if (queued == 0) {
        const int pre_samples = 800;
        for (int p = 0; p < 2; p++) {
            WAVEHDR *hdr = &a->whdr[a->wpos];
            if ((hdr->dwFlags & WHDR_DONE) == 0) break;
            memset(a->wbuf[a->wpos], 0, (size_t)pre_samples * 2 * sizeof(int16_t));
            hdr->dwBufferLength = (DWORD)((size_t)pre_samples * 2 * sizeof(int16_t));
            hdr->dwFlags &= ~WHDR_DONE;
            waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
            a->wpos = (a->wpos + 1) % PANG_WAVEOUT_BUFS;
            queued++;
        }
    }
    int offset = 0;
    int remain = a->pcm_count;
    while (remain > 0) {
        WAVEHDR *hdr = &a->whdr[a->wpos];
        if ((hdr->dwFlags & WHDR_DONE) == 0) break;
        int chunk = (remain > PANG_WAVEOUT_SAMPLES) ? PANG_WAVEOUT_SAMPLES : remain;
        memcpy(a->wbuf[a->wpos], &a->pcm_buf[offset * 2], (size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwBufferLength = (DWORD)((size_t)chunk * 2 * sizeof(int16_t));
        hdr->dwFlags &= ~WHDR_DONE;
        waveOutWrite(a->hwo, hdr, sizeof(WAVEHDR));
        a->wpos = (a->wpos + 1) % PANG_WAVEOUT_BUFS;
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
int  pang_audio_open(void)          { return 0; }
void pang_audio_close(void)         {}
int  pang_audio_is_open(void)       { return 0; }
void pang_audio_clear_buffers(void) { if (g_audio) g_audio->pcm_count = 0; }
void pang_audio_submit(void)        { if (g_audio) g_audio->pcm_count = 0; }
#endif

void pang_audio_set_muted(int muted) {
    if (g_audio) g_audio->muted = muted ? 1 : 0;
}

int pang_audio_is_muted(void) {
    return g_audio ? g_audio->muted : 1;
}

void pang_audio_catchup(uint64_t main_cycles) {
    if (g_audio) pang_audio_catchup_ctx(g_audio, main_cycles);
}

void pang_audio_set_speed(double r) {
    if (!g_audio) return;
    if (r < 0.85) r = 0.85;
    if (r > 1.15) r = 1.15;
    g_audio->speed_ratio = r;
}

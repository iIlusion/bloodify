// Standalone C test harness for sound/linux (no ffmpeg required, no audio hardware required).
#define _POSIX_C_SOURCE 200809L
#include "sound_linux.h"

#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int checks = 0;
#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        exit(1); \
    } \
} while (0)

static uint32_t le32_u(uint32_t v) { return v; }
static void put_le16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void put_be16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static void put_be64(uint8_t *p, uint64_t v) {
    put_be32(p, (uint32_t)(v >> 32));
    put_be32(p + 4, (uint32_t)v);
}

static void write_file(const char *path, const void *data, size_t len) {
    FILE *fp = fopen(path, "wb");
    CHECK(fp != NULL);
    CHECK(fwrite(data, 1, len, fp) == len);
    CHECK(fclose(fp) == 0);
}

static void make_tmp(char *out, size_t cap, const char *name) {
    const char *dir = getenv("SOUND_TEST_DIR");
    if (!dir) dir = "/tmp";
    snprintf(out, cap, "%s/%s", dir, name);
}

// ---- WAV builder ----

static void write_wav_pcm(const char *path, uint32_t rate, uint16_t ch, uint16_t bits,
                          const uint8_t *data, uint32_t data_bytes, bool is_float, bool extensible,
                          uint32_t ch_mask) {
    uint16_t block_align = (uint16_t)(ch * (bits / 8));
    uint32_t fmt_size = extensible ? 40 : 16;
    uint32_t riff_size = 4 + 8 + fmt_size + 8 + data_bytes;
    uint8_t *buf = calloc(1, 8 + riff_size);
    CHECK(buf != NULL);
    memcpy(buf, "RIFF", 4);
    put_le32(buf + 4, riff_size);
    memcpy(buf + 8, "WAVE", 4);
    memcpy(buf + 12, "fmt ", 4);
    put_le32(buf + 16, fmt_size);
    put_le16(buf + 20, extensible ? 0xFFFE : (is_float ? 3 : 1));
    put_le16(buf + 22, ch);
    put_le32(buf + 24, rate);
    put_le32(buf + 28, rate * block_align);
    put_le16(buf + 32, block_align);
    put_le16(buf + 34, bits);
    if (extensible) {
        put_le16(buf + 36, 22);
        put_le16(buf + 38, bits);
        put_le32(buf + 40, ch_mask);
        static const uint8_t pcm_guid[16] = {
            0x01,0x00,0x00,0x00,0x00,0x00,0x10,0x00,0x80,0x00,0x00,0xAA,0x00,0x38,0x9B,0x71
        };
        static const uint8_t flt_guid[16] = {
            0x03,0x00,0x00,0x00,0x00,0x00,0x10,0x00,0x80,0x00,0x00,0xAA,0x00,0x38,0x9B,0x71
        };
        memcpy(buf + 44, is_float ? flt_guid : pcm_guid, 16);
    }
    size_t off = 20 + fmt_size;
    memcpy(buf + off, "data", 4);
    put_le32(buf + off + 4, data_bytes);
    memcpy(buf + off + 8, data, data_bytes);
    write_file(path, buf, 8 + riff_size);
    free(buf);
}

// ---- Tiny FLAC bitwriter & encoder ----

struct bw {
    uint8_t *buf;
    size_t len;
    size_t cap;
    uint64_t acc;
    int bits;
};

static void bw_init(struct bw *w) {
    memset(w, 0, sizeof *w);
    w->cap = 1024;
    w->buf = malloc(w->cap);
    CHECK(w->buf != NULL);
}

static void bw_free(struct bw *w) { free(w->buf); }

static void bw_byte(struct bw *w, uint8_t b) {
    if (w->len == w->cap) {
        w->cap *= 2;
        w->buf = realloc(w->buf, w->cap);
        CHECK(w->buf != NULL);
    }
    w->buf[w->len++] = b;
}

static void bw_bits(struct bw *w, uint64_t v, int n) {
    if (n > 32) {
        int hi = n - 32;
        bw_bits(w, v >> 32, hi);
        bw_bits(w, v & 0xFFFFFFFFULL, 32);
        return;
    }
    for (int i = n - 1; i >= 0; i--) {
        w->acc = (w->acc << 1) | ((v >> i) & 1ULL);
        w->bits++;
        if (w->bits == 8) {
            bw_byte(w, (uint8_t)w->acc);
            w->acc = 0;
            w->bits = 0;
        }
    }
}

static void bw_sbits(struct bw *w, int64_t v, int n) {
    uint64_t mask = (n == 64) ? ~0ULL : ((1ULL << n) - 1ULL);
    bw_bits(w, ((uint64_t)v) & mask, n);
}

static void bw_unary(struct bw *w, uint64_t q) {
    for (uint64_t i = 0; i < q; i++) bw_bits(w, 0, 1);
    bw_bits(w, 1, 1);
}

static void bw_align(struct bw *w) {
    if (w->bits > 0) bw_bits(w, 0, 8 - w->bits);
}

static uint8_t crc8_bytes(const uint8_t *p, size_t n) {
    uint8_t c = 0;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int b = 0; b < 8; b++) c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x07) : (uint8_t)(c << 1);
    }
    return c;
}

static void bw_utf8_u64(struct bw *w, uint64_t v) {
    if (v < 0x80) {
        bw_bits(w, v, 8);
    } else if (v < 0x800) {
        bw_bits(w, 0xC0 | (v >> 6), 8);
        bw_bits(w, 0x80 | (v & 0x3F), 8);
    } else {
        bw_bits(w, 0xE0 | (v >> 12), 8);
        bw_bits(w, 0x80 | ((v >> 6) & 0x3F), 8);
        bw_bits(w, 0x80 | (v & 0x3F), 8);
    }
}

static void bw_write_rice_residuals(struct bw *w, const int64_t *res, uint32_t count, int method, int k) {
    bw_bits(w, (uint64_t)method, 2); // 0=Rice, 1=Rice2
    bw_bits(w, 0, 4); // partition order 0 (1 partition)
    bw_bits(w, (uint64_t)k, method == 0 ? 4 : 5);
    for (uint32_t i = 0; i < count; i++) {
        int64_t s = res[i];
        uint64_t u = (s >= 0) ? ((uint64_t)s << 1) : (((uint64_t)(-s - 1) << 1) | 1ULL);
        uint64_t q = u >> k;
        uint64_t r = k > 0 ? (u & ((1ULL << k) - 1ULL)) : 0;
        bw_unary(w, q);
        if (k > 0) bw_bits(w, r, k);
    }
}

static void flac_write_header(struct bw *w, uint32_t block_size, uint32_t rate, uint32_t ch,
                              uint32_t bps, uint64_t total_samples, bool has_seektable,
                              uint64_t sp_sample, uint64_t sp_offset, uint16_t sp_samples) {
    bw_byte(w, 'f'); bw_byte(w, 'L'); bw_byte(w, 'a'); bw_byte(w, 'C');
    // STREAMINFO block
    bw_byte(w, has_seektable ? 0x00 : 0x80);
    bw_byte(w, 0); bw_byte(w, 0); bw_byte(w, 34);
    uint8_t si[34];
    memset(si, 0, sizeof si);
    put_be16(si, (uint16_t)block_size);
    put_be16(si + 2, (uint16_t)block_size);
    uint32_t packed = (rate << 12) | ((ch - 1) << 9) | ((bps - 1) << 4) | (uint32_t)(total_samples >> 32);
    put_be32(si + 10, packed);
    put_be32(si + 14, (uint32_t)(total_samples & 0xFFFFFFFFu));
    for (int i = 0; i < 34; i++) bw_byte(w, si[i]);

    if (has_seektable) {
        bw_byte(w, 0x83); // last + SEEKTABLE
        bw_byte(w, 0); bw_byte(w, 0); bw_byte(w, 18);
        uint8_t sp[18];
        put_be64(sp, sp_sample);
        put_be64(sp + 8, sp_offset);
        put_be16(sp + 16, sp_samples);
        for (int i = 0; i < 18; i++) bw_byte(w, sp[i]);
    }
}

static void flac_begin_frame(struct bw *w, uint32_t block_size, uint32_t rate,
                             uint32_t ch_assign, uint32_t bps, uint64_t frame_no, bool corrupt_crc) {
    size_t start = w->len;
    bw_bits(w, 0x3FFE, 14);
    bw_bits(w, 0, 1); // reserved
    bw_bits(w, 0, 1); // fixed blocksize
    bw_bits(w, 6, 4); // 8-bit (block_size - 1)
    uint32_t sr_code = 13; // 16-bit Hz
    if (rate == 44100) sr_code = 9;
    else if (rate == 48000) sr_code = 10;
    bw_bits(w, sr_code, 4);
    bw_bits(w, ch_assign, 4);
    uint32_t bps_code = 0; // from STREAMINFO
    (void)bps;
    bw_bits(w, bps_code, 3);
    bw_bits(w, 0, 1); // reserved
    bw_utf8_u64(w, frame_no);
    bw_bits(w, block_size - 1, 8);
    if (sr_code == 13) bw_bits(w, rate, 16);
    bw_align(w);
    uint8_t c8 = crc8_bytes(w->buf + start, w->len - start);
    bw_byte(w, corrupt_crc ? (uint8_t)(c8 ^ 0xFF) : c8);
}

static void flac_end_frame(struct bw *w) {
    bw_align(w);
    bw_byte(w, 0);
    bw_byte(w, 0); // CRC-16 placeholder (decoder reads/consumes)
}

static void flac_sub_constant(struct bw *w, int64_t val, uint32_t bps) {
    bw_bits(w, 0, 1); // pad
    bw_bits(w, 0, 6); // CONSTANT
    bw_bits(w, 0, 1); // no wasted
    bw_sbits(w, val, (int)bps);
}

static void flac_sub_verbatim(struct bw *w, const int64_t *s, uint32_t n, uint32_t bps) {
    bw_bits(w, 0, 1);
    bw_bits(w, 1, 6); // VERBATIM
    bw_bits(w, 0, 1);
    for (uint32_t i = 0; i < n; i++) bw_sbits(w, s[i], (int)bps);
}

static void flac_sub_fixed(struct bw *w, const int64_t *s, uint32_t n, uint32_t bps,
                           uint32_t order, int method, int k) {
    bw_bits(w, 0, 1);
    bw_bits(w, 8 + order, 6);
    bw_bits(w, 0, 1);
    for (uint32_t i = 0; i < order; i++) bw_sbits(w, s[i], (int)bps);
    int64_t res[512];
    for (uint32_t i = order; i < n; i++) {
        int64_t p = 0;
        switch (order) {
        case 0: p = 0; break;
        case 1: p = s[i - 1]; break;
        case 2: p = 2 * s[i - 1] - s[i - 2]; break;
        case 3: p = 3 * s[i - 1] - 3 * s[i - 2] + s[i - 3]; break;
        case 4: p = 4 * s[i - 1] - 6 * s[i - 2] + 4 * s[i - 3] - s[i - 4]; break;
        }
        res[i - order] = s[i] - p;
    }
    bw_write_rice_residuals(w, res, n - order, method, k);
}

static void flac_sub_lpc(struct bw *w, const int64_t *s, uint32_t n, uint32_t bps,
                         uint32_t order, int prec, int shift, const int64_t *coef, int k) {
    bw_bits(w, 0, 1);
    bw_bits(w, 32 + (order - 1), 6);
    bw_bits(w, 0, 1);
    for (uint32_t i = 0; i < order; i++) bw_sbits(w, s[i], (int)bps);
    bw_bits(w, (uint64_t)(prec - 1), 4);
    bw_sbits(w, shift, 5);
    for (uint32_t j = 0; j < order; j++) bw_sbits(w, coef[j], prec);
    int64_t res[512];
    for (uint32_t i = order; i < n; i++) {
        int64_t sum = 0;
        for (uint32_t j = 0; j < order; j++) sum += coef[j] * s[i - 1 - j];
        res[i - order] = s[i] - (sum >> shift);
    }
    bw_write_rice_residuals(w, res, n - order, 0, k);
}

// ---- Test routines ----

static void test_wav_formats(void) {
    char p[256];
    const uint32_t frames = 2000;
    struct sm_file_info info;
    struct sm_file *f = NULL;

    // 1. 16-bit PCM stereo 44.1 kHz
    int16_t pcm16[frames * 2];
    for (uint32_t i = 0; i < frames; i++) {
        pcm16[i * 2] = (int16_t)(16384.0 * sin(2.0 * M_PI * 440.0 * i / 44100.0));
        pcm16[i * 2 + 1] = (int16_t)(8192.0 * cos(2.0 * M_PI * 880.0 * i / 44100.0));
    }
    make_tmp(p, sizeof p, "t16.wav");
    write_wav_pcm(p, 44100, 2, 16, (const uint8_t *)pcm16, sizeof pcm16, false, false, 0);
    CHECK(sm_file_open((const uint8_t *)p, strlen(p), &info, &f) == 0);
    CHECK(info.format == 0x6C70636Du);
    CHECK(info.rate == 44100.0 && info.channels == 2 && info.bits == 16 && info.frames == frames);
    float out[frames * 2];
    CHECK(sm_file_read(f, out, frames * 2) == frames);
    for (uint32_t i = 0; i < frames * 2; i++) {
        CHECK(out[i] == (float)pcm16[i] / 32768.0f);
    }
    CHECK(sm_file_read(f, out, 64) == 0);
    // Exact seek
    CHECK(sm_file_seek(f, 777) == 0);
    float part[200];
    CHECK(sm_file_read(f, part, 200) == 100);
    for (uint32_t i = 0; i < 200; i++) {
        CHECK(part[i] == out[777 * 2 + i]);
    }
    sm_file_close(f);

    // 2. 8-bit unsigned PCM mono 44.1 kHz
    uint8_t pcm8[256];
    for (uint32_t i = 0; i < 256; i++) pcm8[i] = (uint8_t)i;
    make_tmp(p, sizeof p, "t8m.wav");
    write_wav_pcm(p, 44100, 1, 8, pcm8, sizeof pcm8, false, false, 0);
    CHECK(sm_file_open((const uint8_t *)p, strlen(p), &info, &f) == 0);
    CHECK(info.channels == 1 && info.bits == 8 && info.frames == 256);
    float out8[256 * 2];
    CHECK(sm_file_read(f, out8, 256 * 2) == 256);
    for (uint32_t i = 0; i < 256; i++) {
        float exp = ((float)pcm8[i] - 128.0f) / 128.0f;
        CHECK(out8[i * 2] == exp && out8[i * 2 + 1] == exp);
    }
    sm_file_close(f);

    // 3. 24-bit PCM stereo (WAVE_FORMAT_EXTENSIBLE)
    uint8_t pcm24[100 * 2 * 3];
    int32_t ref24[100 * 2];
    for (uint32_t i = 0; i < 200; i++) {
        int32_t v = (int32_t)((int32_t)(i - 100) * 50000);
        ref24[i] = v;
        pcm24[i * 3] = (uint8_t)v;
        pcm24[i * 3 + 1] = (uint8_t)(v >> 8);
        pcm24[i * 3 + 2] = (uint8_t)(v >> 16);
    }
    make_tmp(p, sizeof p, "t24e.wav");
    write_wav_pcm(p, 44100, 2, 24, pcm24, sizeof pcm24, false, true, 0x3);
    CHECK(sm_file_open((const uint8_t *)p, strlen(p), &info, &f) == 0);
    CHECK(info.format == 0x6C70636Du && info.bits == 24 && info.frames == 100);
    float out24[200];
    CHECK(sm_file_read(f, out24, 200) == 100);
    for (uint32_t i = 0; i < 200; i++) {
        CHECK(fabsf(out24[i] - (float)ref24[i] / 8388608.0f) < 1e-6f);
    }
    sm_file_close(f);

    // 4. 32-bit signed PCM stereo
    int32_t pcm32[64 * 2];
    for (uint32_t i = 0; i < 128; i++) pcm32[i] = (int32_t)le32_u((i - 64) * 16777216u);
    make_tmp(p, sizeof p, "t32s.wav");
    write_wav_pcm(p, 44100, 2, 32, (const uint8_t *)pcm32, sizeof pcm32, false, false, 0);
    CHECK(sm_file_open((const uint8_t *)p, strlen(p), &info, &f) == 0);
    CHECK(info.bits == 32 && info.frames == 64);
    float out32[128];
    CHECK(sm_file_read(f, out32, 128) == 64);
    for (uint32_t i = 0; i < 128; i++) {
        CHECK(fabsf(out32[i] - (float)((double)pcm32[i] / 2147483648.0)) < 1e-6f);
    }
    sm_file_close(f);

    // 5. 32-bit IEEE float stereo 48 kHz -> 44.1 kHz resampling + exact bit-for-bit seek
    const uint32_t n48 = 9600; // 200 ms at 48 kHz
    float f48[n48 * 2];
    for (uint32_t i = 0; i < n48; i++) {
        f48[i * 2] = 0.5f * sinf((float)(2.0 * M_PI * 1000.0 * i / 48000.0));
        f48[i * 2 + 1] = -0.3f * sinf((float)(2.0 * M_PI * 440.0 * i / 48000.0));
    }
    make_tmp(p, sizeof p, "t48f.wav");
    write_wav_pcm(p, 48000, 2, 32, (const uint8_t *)f48, sizeof f48, true, false, 0);
    CHECK(sm_file_open((const uint8_t *)p, strlen(p), &info, &f) == 0);
    CHECK(info.format == 0x6C70636Du && info.rate == 48000.0 && info.bits == 32);
    CHECK(info.frames >= 8820 && info.frames <= 8821);
    float *seq = calloc(info.frames * 2, sizeof(float));
    CHECK(seq != NULL);
    int64_t total = 0;
    while (total < (int64_t)info.frames) {
        int64_t got = sm_file_read(f, seq + total * 2, 1024);
        CHECK(got > 0);
        total += got;
    }
    CHECK((uint64_t)total == info.frames);
    // Verify resampled sine wave matches expected 1000 Hz / -440 Hz in interior.
    double max_err = 0.0;
    for (uint32_t i = 200; i < info.frames - 200; i++) {
        double t = (double)i / 44100.0;
        double el = 0.5 * sin(2.0 * M_PI * 1000.0 * t);
        double er = -0.3 * sin(2.0 * M_PI * 440.0 * t);
        double dl = fabs((double)seq[i * 2] - el);
        double dr = fabs((double)seq[i * 2 + 1] - er);
        if (dl > max_err) max_err = dl;
        if (dr > max_err) max_err = dr;
    }
    CHECK(max_err < 0.005);
    // Verify exact bit-for-bit deterministic seeking across random offsets.
    uint64_t positions[] = {0, 1, 17, 441, 1234, 4410, 8000, info.frames - 10};
    for (size_t k = 0; k < sizeof(positions) / sizeof(positions[0]); k++) {
        uint64_t at = positions[k];
        CHECK(sm_file_seek(f, at) == 0);
        float chk[400];
        int64_t got = sm_file_read(f, chk, 400);
        int64_t want = (info.frames - at < 200) ? (int64_t)(info.frames - at) : 200;
        CHECK(got == want);
        CHECK(memcmp(chk, seq + at * 2, (size_t)got * 8) == 0);
    }
    free(seq);
    sm_file_close(f);

    // 6. 5.1 WAVE_FORMAT_EXTENSIBLE downmix
    float s51[100 * 6];
    memset(s51, 0, sizeof s51);
    for (uint32_t i = 0; i < 100; i++) s51[i * 6 + 2] = 0.5f; // Center only
    make_tmp(p, sizeof p, "t51.wav");
    write_wav_pcm(p, 44100, 6, 32, (const uint8_t *)s51, sizeof s51, true, true, 0x3F);
    CHECK(sm_file_open((const uint8_t *)p, strlen(p), &info, &f) == 0);
    float o51[200];
    CHECK(sm_file_read(f, o51, 200) == 100);
    CHECK(fabsf(o51[0] - 0.146447f) < 0.0005f && fabsf(o51[1] - 0.146447f) < 0.0005f);
    sm_file_close(f);

    printf("  WAV tests passed\n");
}

static void test_flac_formats(void) {
    char p[256];
    struct sm_file_info info;
    struct sm_file *f = NULL;

    const uint32_t B = 64;
    const uint32_t nframes = 5; // 5 * 64 = 320 samples
    const uint32_t total = B * nframes;

    int64_t ref_l[total], ref_r[total];
    for (uint32_t i = 0; i < total; i++) {
        ref_l[i] = (int64_t)(8000.0 * sin(2.0 * M_PI * 440.0 * i / 44100.0));
        ref_r[i] = (int64_t)(4000.0 * cos(2.0 * M_PI * 660.0 * i / 44100.0));
    }

    // Build a multi-frame FLAC exercising:
    // frame 0: independent stereo, CONSTANT + VERBATIM
    // frame 1: mid-side stereo, FIXED order 1 + FIXED order 2 (Rice)
    // frame 2: left-side stereo, FIXED order 3 + FIXED order 4 (Rice2)
    // frame 3: right-side stereo, LPC order 2 + FIXED order 0
    // frame 4: independent stereo, VERBATIM + LPC order 1
    // First fix ref_l/ref_r frame 0 left to constant so encoder/decoder match.
    for (uint32_t i = 0; i < B; i++) ref_l[i] = 1234;

    struct bw w;
    bw_init(&w);
    flac_write_header(&w, B, 44100, 2, 16, total, false, 0, 0, 0);

    // Frame 0: independent (ch_assign=1)
    flac_begin_frame(&w, B, 44100, 1, 16, 0, false);
    flac_sub_constant(&w, 1234, 16);
    flac_sub_verbatim(&w, ref_r, B, 16);
    flac_end_frame(&w);

    // Frame 1: mid-side (ch_assign=10)
    int64_t mid[B], side[B];
    for (uint32_t i = 0; i < B; i++) {
        int64_t l = ref_l[B + i], r = ref_r[B + i];
        mid[i] = (l + r) >> 1;
        side[i] = l - r;
    }
    flac_begin_frame(&w, B, 44100, 10, 16, 1, false);
    flac_sub_fixed(&w, mid, B, 16, 1, 0, 6);
    flac_sub_fixed(&w, side, B, 17, 2, 0, 6);
    flac_end_frame(&w);

    // Frame 2: left-side (ch_assign=8), FIXED 3 + FIXED 4, Rice2
    for (uint32_t i = 0; i < B; i++) {
        side[i] = ref_l[2 * B + i] - ref_r[2 * B + i];
    }
    flac_begin_frame(&w, B, 44100, 8, 16, 2, false);
    flac_sub_fixed(&w, ref_l + 2 * B, B, 16, 3, 1, 5);
    flac_sub_fixed(&w, side, B, 17, 4, 1, 5);
    flac_end_frame(&w);

    // Frame 3: right-side (ch_assign=9), LPC order 2 + FIXED 0
    for (uint32_t i = 0; i < B; i++) {
        side[i] = ref_l[3 * B + i] - ref_r[3 * B + i];
    }
    int64_t coef2[2] = { 2, -1 }; // shift 0
    flac_begin_frame(&w, B, 44100, 9, 16, 3, false);
    flac_sub_lpc(&w, side, B, 17, 2, 6, 0, coef2, 6);
    flac_sub_fixed(&w, ref_r + 3 * B, B, 16, 0, 0, 11);
    flac_end_frame(&w);

    // Frame 4: independent (ch_assign=1), VERBATIM + LPC order 1 with shift
    int64_t coef1[1] = { 15 }; // shift 4 -> ~0.9375 * x[-1]
    flac_begin_frame(&w, B, 44100, 1, 16, 4, false);
    flac_sub_verbatim(&w, ref_l + 4 * B, B, 16);
    flac_sub_lpc(&w, ref_r + 4 * B, B, 16, 1, 6, 4, coef1, 6);
    flac_end_frame(&w);

    make_tmp(p, sizeof p, "t_multi.flac");
    write_file(p, w.buf, w.len);
    bw_free(&w);

    CHECK(sm_file_open((const uint8_t *)p, strlen(p), &info, &f) == 0);
    CHECK(info.format == 0x666C6163u);
    CHECK(info.rate == 44100.0 && info.channels == 2 && info.bits == 16 && info.frames == total);
    float out[total * 2];
    CHECK(sm_file_read(f, out, total * 2) == total);
    for (uint32_t i = 0; i < total; i++) {
        CHECK(out[i * 2] == (float)ref_l[i] / 32768.0f);
        CHECK(out[i * 2 + 1] == (float)ref_r[i] / 32768.0f);
    }
    CHECK(sm_file_read(f, out, 32) == 0);

    // Exact deterministic seek across all frames (backwards & forwards)
    uint64_t seeks[] = { 300, 130, 0, 200, 64, 191, 256, 319 };
    for (size_t k = 0; k < sizeof(seeks) / sizeof(seeks[0]); k++) {
        uint64_t at = seeks[k];
        CHECK(sm_file_seek(f, at) == 0);
        float part[64];
        int64_t got = sm_file_read(f, part, 64);
        int64_t want = (total - at < 32) ? (int64_t)(total - at) : 32;
        CHECK(got == want);
        CHECK(memcmp(part, out + at * 2, (size_t)got * 8) == 0);
    }
    sm_file_close(f);

    // 24-bit mono FLAC with SEEKTABLE at 48 kHz -> resampled + exact seek
    const uint32_t total24 = B * 4;
    int64_t m24[total24];
    for (uint32_t i = 0; i < total24; i++) {
        m24[i] = (int64_t)(1000000.0 * sin(2.0 * M_PI * 500.0 * i / 48000.0));
    }
    struct bw w2, f1_bw;
    bw_init(&w2);
    bw_init(&f1_bw);
    flac_begin_frame(&f1_bw, B, 48000, 0, 24, 0, false);
    flac_sub_verbatim(&f1_bw, m24, B, 24);
    flac_end_frame(&f1_bw);
    size_t sp_offset = f1_bw.len;
    bw_free(&f1_bw);

    flac_write_header(&w2, B, 48000, 1, 24, 0 /* streaming total=0 scan */, true, B, sp_offset, B);
    for (uint32_t fr = 0; fr < 4; fr++) {
        flac_begin_frame(&w2, B, 48000, 0, 24, fr, false);
        flac_sub_verbatim(&w2, m24 + fr * B, B, 24);
        flac_end_frame(&w2);
    }
    make_tmp(p, sizeof p, "t24_48.flac");
    write_file(p, w2.buf, w2.len);
    bw_free(&w2);

    CHECK(sm_file_open((const uint8_t *)p, strlen(p), &info, &f) == 0);
    CHECK(info.format == 0x666C6163u && info.rate == 48000.0 && info.channels == 1 && info.bits == 24);
    float *seq24 = calloc(info.frames * 2, sizeof(float));
    CHECK(sm_file_read(f, seq24, info.frames * 2) == (int64_t)info.frames);
    // Check mono doubled & exact seek
    for (uint32_t i = 0; i < info.frames; i++) {
        CHECK(seq24[i * 2] == seq24[i * 2 + 1]);
    }
    CHECK(sm_file_seek(f, 80) == 0);
    float p24[100];
    CHECK(sm_file_read(f, p24, 100) == 50);
    CHECK(memcmp(p24, seq24 + 80 * 2, 50 * 8) == 0);
    free(seq24);
    sm_file_close(f);

    // Corrupt header CRC-8 should fail cleanly on read
    struct bw wc;
    bw_init(&wc);
    flac_write_header(&wc, B, 44100, 1, 16, B, false, 0, 0, 0);
    flac_begin_frame(&wc, B, 44100, 0, 16, 0, true);
    flac_sub_constant(&wc, 0, 16);
    flac_end_frame(&wc);
    make_tmp(p, sizeof p, "t_badcrc.flac");
    write_file(p, wc.buf, wc.len);
    bw_free(&wc);
    CHECK(sm_file_open((const uint8_t *)p, strlen(p), &info, &f) == 0);
    float badbuf[128];
    CHECK(sm_file_read(f, badbuf, 128) < 0);
    sm_file_close(f);

    printf("  FLAC tests passed\n");
}

// ---- MP3 test fixture ----
// 0.5s 440Hz sine, stereo 44100Hz, 64kbps (4388 bytes, ~0.548s with encoder padding)
// Generated with:
//   ffmpeg -f lavfi -i "sine=frequency=440:sample_rate=44100:duration=0.5" \
//     -ac 2 -codec:a libmp3lame -b:a 64k -write_xing 0 -id3v2_version 0 tone.mp3
static const char MP3_FIXTURE_B64[] =
    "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"
    "xAkwzp6VMMKEOTCUwUcwTMCpMBxAvTAhQJMwJcAYDAKMDACiYjJOZiCcDdgBKAIoexEoAna4hKIR"
    "bwQEhwupwpahTnmVlgEG3Lu6srRsj2v2tP7iAIAHo/Ho+Hw+FwmAAABeww4HmnK/x4yfuh//PDuz"
    "YRd0Uvf8xME7MtgTv/5tRoAE//tSZPuP8uMawoP7EbIAAA0gAAABC1RVCg5+okgAADSAAAAEmjSw"
    "zWv//mdCiw0w48DG4jNT1X//x4YFQIQHEgi861N9am///0cy9EEsHQ0iuWrWWsv///7cYsZyyx5w"
    "Vkd/+AMCIDoXncpMQU1FMy4xMDCqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqq"
    "qqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqr/"
    "+1Jk9o3ydgjDk5/YkAAADSAAAAELUFUKDn6iSAAANIAAAASqqqqqqqqqqkxBTUUzLjEwMKqqqqqq"
    "qqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqq"
    "qqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqq"
    "qqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqv/7UmT4AAMzF8ONfGAAAAANIKAA"
    "AQ7Eq2G5vRAYAAA0gwAAAKqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqq"
    "qqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqq"
    "qqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqq"
    "qqqqqqqqqqqqqqqqqqqqqqqq//tSZKkP8AAAaQcAAAgAAA0g4AABAAABpAAAACAAADSAAAAEqqqq"
    "qqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqq"
    "qqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqq"
    "qqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqo=";

static int b64_val(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static size_t b64_decode(const char *src, uint8_t *out, size_t cap) {
    size_t n = 0;
    uint32_t buf = 0;
    int bits = 0;
    for (const char *p = src; *p; p++) {
        if (*p == '=') break;
        int v = b64_val((unsigned char)*p);
        CHECK(v >= 0);
        buf = (buf << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            CHECK(n < cap);
            out[n++] = (uint8_t)((buf >> bits) & 0xFF);
        }
    }
    return n;
}

static float max_abs_f32(const float *x, size_t n) {
    float m = 0.0f;
    for (size_t i = 0; i < n; i++) {
        float a = fabsf(x[i]);
        if (a > m) m = a;
    }
    return m;
}

static void test_mp3_formats(void) {
    uint8_t mp3[4600];
    size_t mp3_len = b64_decode(MP3_FIXTURE_B64, mp3, sizeof mp3);
    CHECK(mp3_len == 4388);

    char p[256];
    make_tmp(p, sizeof p, "tone.mp3");
    write_file(p, mp3, mp3_len);

    struct sm_file_info info;
    struct sm_file *f = NULL;
    CHECK(sm_file_open((const uint8_t *)p, strlen(p), &info, &f) == 0);
    CHECK(info.format == 0x2E6D7033u); // '.mp3'
    CHECK(info.rate == 44100.0);
    CHECK(info.channels == 2);
    CHECK(info.bits == 0);
    CHECK(info.bit_rate >= 48000 && info.bit_rate <= 80000);
    CHECK(info.frames >= 22000 && info.frames <= 26000);

    size_t total_floats = (size_t)info.frames * 2;
    float *all = calloc(total_floats, sizeof(float));
    CHECK(all != NULL);
    int64_t total_got = 0;
    while ((size_t)total_got < info.frames) {
        size_t chunk = (size_t)info.frames - (size_t)total_got;
        if (chunk > 4096) chunk = 4096;
        int64_t got = sm_file_read(f, all + total_got * 2, chunk * 2);
        CHECK(got >= 0);
        if (got == 0) break;
        total_got += got;
    }
    CHECK(total_got == (int64_t)info.frames);
    float eof_buf[16];
    CHECK(sm_file_read(f, eof_buf, 16) == 0);
    CHECK(max_abs_f32(all, total_floats) > 0.05f);

    // Seek to ~half -> non-silent and matches sequential decode
    uint64_t mid = info.frames / 2;
    CHECK(sm_file_seek(f, mid) == 0);
    float half[2000];
    CHECK(sm_file_read(f, half, 2000) == 1000);
    CHECK(max_abs_f32(half, 2000) > 0.05f);
    CHECK(memcmp(half, all + mid * 2, 2000 * sizeof(float)) == 0);

    // Seek to 0 -> re-reads bit-for-bit identical
    CHECK(sm_file_seek(f, 0) == 0);
    float *again = calloc(total_floats, sizeof(float));
    CHECK(again != NULL);
    CHECK(sm_file_read(f, again, total_floats) == (int64_t)info.frames);
    CHECK(memcmp(again, all, total_floats * sizeof(float)) == 0);
    free(again);
    sm_file_close(f);

    // ID3v2.3 tag prefix (syncsafe size 16 bytes)
    uint8_t id3v23[10 + 16];
    memset(id3v23, 0, sizeof id3v23);
    memcpy(id3v23, "ID3\x03\x00\x00\x00\x00\x00\x10", 10);
    uint8_t *with_v23 = malloc(sizeof id3v23 + mp3_len);
    CHECK(with_v23 != NULL);
    memcpy(with_v23, id3v23, sizeof id3v23);
    memcpy(with_v23 + sizeof id3v23, mp3, mp3_len);
    make_tmp(p, sizeof p, "tone_id3v23.mp3");
    write_file(p, with_v23, sizeof id3v23 + mp3_len);
    free(with_v23);

    CHECK(sm_file_open((const uint8_t *)p, strlen(p), &info, &f) == 0);
    CHECK(info.format == 0x2E6D7033u && info.frames == (uint64_t)total_got);
    float *v23_pcm = calloc(total_floats, sizeof(float));
    CHECK(v23_pcm != NULL);
    CHECK(sm_file_read(f, v23_pcm, total_floats) == total_got);
    CHECK(memcmp(v23_pcm, all, total_floats * sizeof(float)) == 0);
    free(v23_pcm);
    sm_file_close(f);

    // ID3v2.4 tag prefix with footer flag (0x10) + 10-byte footer
    uint8_t id3v24[10 + 16 + 10];
    memset(id3v24, 0, sizeof id3v24);
    memcpy(id3v24, "ID3\x04\x00\x10\x00\x00\x00\x10", 10);
    memcpy(id3v24 + 10 + 16, "3DI\x04\x00\x10\x00\x00\x00\x10", 10);
    uint8_t *with_v24 = malloc(sizeof id3v24 + mp3_len);
    CHECK(with_v24 != NULL);
    memcpy(with_v24, id3v24, sizeof id3v24);
    memcpy(with_v24 + sizeof id3v24, mp3, mp3_len);
    make_tmp(p, sizeof p, "tone_id3v24f.mp3");
    write_file(p, with_v24, sizeof id3v24 + mp3_len);
    free(with_v24);

    CHECK(sm_file_open((const uint8_t *)p, strlen(p), &info, &f) == 0);
    CHECK(info.format == 0x2E6D7033u && info.frames == (uint64_t)total_got);
    float *v24_pcm = calloc(total_floats, sizeof(float));
    CHECK(v24_pcm != NULL);
    CHECK(sm_file_read(f, v24_pcm, total_floats) == total_got);
    CHECK(memcmp(v24_pcm, all, total_floats * sizeof(float)) == 0);
    free(v24_pcm);
    sm_file_close(f);

    // Valid ID3v2 header followed by garbage -> honest non-zero error
    uint8_t bad_id3[10 + 16 + 64];
    memset(bad_id3, 'x', sizeof bad_id3);
    memcpy(bad_id3, "ID3\x03\x00\x00\x00\x00\x00\x10", 10);
    make_tmp(p, sizeof p, "bad_id3.mp3");
    write_file(p, bad_id3, sizeof bad_id3);
    int32_t rc = sm_file_open((const uint8_t *)p, strlen(p), &info, &f);
    CHECK(rc != 0 && rc != SM_NO_ENTRY);

    // Truncated MP3 (too short for even one frame) -> honest error
    make_tmp(p, sizeof p, "trunc.mp3");
    write_file(p, mp3, 50);
    rc = sm_file_open((const uint8_t *)p, strlen(p), &info, &f);
    CHECK(rc != 0 && rc != SM_NO_ENTRY);

    free(all);
    printf("  MP3 tests passed\n");
}

static void test_unsupported_and_missing(void) {
    char p[256];
    struct sm_file_info info;
    struct sm_file *f = NULL;

    // Missing file -> SM_NO_ENTRY
    make_tmp(p, sizeof p, "does_not_exist.wav");
    unlink(p);
    CHECK(sm_file_open((const uint8_t *)p, strlen(p), &info, &f) == SM_NO_ENTRY);
    CHECK(f == NULL);

    // Empty file -> non-zero, not SM_NO_ENTRY
    make_tmp(p, sizeof p, "empty.wav");
    write_file(p, "", 0);
    int32_t rc = sm_file_open((const uint8_t *)p, strlen(p), &info, &f);
    CHECK(rc != 0 && rc != SM_NO_ENTRY);

    // Garbage / fake MP3
    make_tmp(p, sizeof p, "fake.mp3");
    const uint8_t mp3[] = "ID3\x03\x00\x00\x00\x00\x00\x10\x00\x00\x00\x00\x00\x00\xFF\xFB\x90\x00garbage";
    write_file(p, mp3, sizeof mp3);
    rc = sm_file_open((const uint8_t *)p, strlen(p), &info, &f);
    CHECK(rc != 0 && rc != SM_NO_ENTRY);

    // AIFF, which is not read here
    make_tmp(p, sizeof p, "fake.aiff");
    const uint8_t aiff[] = {
        'F','O','R','M', 0,0,0,0x20, 'A','I','F','F', 'C','O','M','M', 0,0,0,0x12, 0,0x02
    };
    write_file(p, aiff, sizeof aiff);
    rc = sm_file_open((const uint8_t *)p, strlen(p), &info, &f);
    CHECK(rc != 0 && rc != SM_NO_ENTRY);

    printf("  Unsupported/missing tests passed\n");
}

static void test_speaker(void) {
    struct sm_speaker *s = sm_speaker_new(4000);
    CHECK(s != NULL);
    struct sm_speaker_state st;

    float in[8000];
    for (int i = 0; i < 8000; i++) in[i] = 0.5f;
    CHECK(sm_speaker_write(s, in, 8000) == 4000);
    CHECK(sm_speaker_write(s, in, 2) == 0);

    // Paused initially -> silence
    float out[4000];
    sm_speaker_pull(s, out, 2000, 0);
    CHECK(out[0] == 0.0f && out[1999] == 0.0f);
    sm_speaker_state(s, 0, &st);
    CHECK(st.queued == 4000 && !st.playing);

    // Play -> fade in, then steady 0.5
    sm_speaker_play(s, true);
    sm_speaker_pull(s, out, 4000, 1000000000ull);
    CHECK(out[0] < 0.001f && out[3999] == 0.5f);

    // Volume ramp
    sm_speaker_volume(s, 0.25f);
    sm_speaker_pull(s, out, 4000, 2000000000ull);
    CHECK(fabsf(out[3999] - 0.125f) < 1e-5f);

    // Underrun counting
    sm_speaker_pull(s, out, 1000, 3000000000ull);
    sm_speaker_state(s, 4000000000ull, &st);
    CHECK(st.underruns == 1 && st.missing == 500);

    // Flush & unplug
    sm_speaker_flush(s);
    sm_speaker_state(s, 5000000000ull, &st);
    CHECK(st.heard == 0 && st.queued == 0);
    CHECK(sm_speaker_write(s, in, 2000) == 1000);
    sm_speaker_unplug(s);
    sm_speaker_state(s, 0, &st);
    CHECK(st.unplugged && !st.playing && st.queued == 1000);

    // PipeWire connect on headless box: must return honest non-zero error without crashing.
    int32_t conn = sm_speaker_connect(s);
    printf("  sm_speaker_connect returned %d (expected non-zero without PipeWire daemon, or 0 if running)\n", conn);
    if (conn != 0) {
        sm_speaker_state(s, 0, &st);
        CHECK(st.error != 0);
    }
    sm_speaker_free(s);
    printf("  Speaker tests passed\n");
}

static void test_tap(void) {
    struct sm_tap_state st;

    // A process that plays nothing: with PipeWire or without, nothing opens
    struct sm_tap *real = sm_tap_new(1234, true);
    CHECK(real != NULL);
    sm_tap_state(real, &st);
    CHECK(!st.open);
    sm_tap_free(real);

    // PID 0 -> in-memory ring buffer works for tests
    struct sm_tap *test = sm_tap_new(0, true);
    CHECK(test != NULL);
    float in[200];
    for (int i = 0; i < 200; i++) in[i] = (float)i * 0.001f;
    sm_tap_put(test, in, 200);
    sm_tap_state(test, &st);
    CHECK(!st.open && st.error == 0 && st.waiting == 100 && st.quiet_ms < 5000);
    float out[200];
    CHECK(sm_tap_read(test, out, 200) == 100);
    CHECK(memcmp(in, out, sizeof in) == 0);
    sm_tap_state(test, &st);
    CHECK(st.waiting == 0);
    sm_tap_free(test);
    printf("  Tap tests passed\n");
}

int main(void) {
    char tmp[] = "/tmp/blood-sound-linux-XXXXXX";
    CHECK(mkdtemp(tmp) != NULL);
    setenv("SOUND_TEST_DIR", tmp, 1);

    test_wav_formats();
    test_flac_formats();
    test_mp3_formats();
    test_unsupported_and_missing();
    test_speaker();
    test_tap();

    // Clean temp files
    const char *files[] = {
        "t16.wav", "t8m.wav", "t24e.wav", "t32s.wav", "t48f.wav", "t51.wav",
        "t_multi.flac", "t24_48.flac", "t_badcrc.flac",
        "tone.mp3", "tone_id3v23.mp3", "tone_id3v24f.mp3", "bad_id3.mp3", "trunc.mp3",
        "empty.wav", "fake.mp3", "fake.aiff"
    };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        char p[256];
        snprintf(p, sizeof p, "%s/%s", tmp, files[i]);
        unlink(p);
    }
    rmdir(tmp);

    printf("ALL %d C CHECKS PASSED\n", checks);
    return 0;
}

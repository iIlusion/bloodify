// Sound files on Linux: WAV (RIFF/WAVE), native FLAC (fLaC), and MP3 (via vendored minimp3), decoded to stereo f32 at 44.1 kHz.
// Unsupported formats (AAC, ALAC, AIFF, etc.) return an honest non-zero error; never fake success.
#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#include "sound_linux.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RATE 44100.0
#define MOST_CHANNELS 32
#define BLOCK 4096
#define SINC_HALF 16
#define RES_BUF_CAP 4096

#define FMT_LPCM 0x6C70636Du // 'lpcm'
#define FMT_FLAC 0x666C6163u // 'flac'
#define FMT_MP3  0x2E6D7033u // '.mp3'

#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wcast-align"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wshift-negative-value"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#endif
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_FLOAT_OUTPUT
#include "minimp3.h"
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#define ERR_NOT_SOUND -1
#define ERR_DAMAGED   -2

// ---- Little / big endian helpers ----

static uint16_t rd_le16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t rd_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t rd_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t rd_be64(const uint8_t *p) {
    return ((uint64_t)rd_be32(p) << 32) | (uint64_t)rd_be32(p + 4);
}

static int64_t gcd64(int64_t a, int64_t b) {
    while (b) {
        int64_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

// ---- Buffered bit reader for FLAC ----

#define BR_CAP 16384

struct br {
    FILE *fp;
    uint8_t buf[BR_CAP];
    size_t pos;
    size_t end;
    uint64_t file_pos; // file offset corresponding to buf[0]
    uint64_t acc;
    int bits; // valid bits in acc (MSB-aligned in low `bits` bits)
    bool eof;
    bool err;
    uint8_t crc8;
    bool track_crc8;
};

static uint8_t flac_crc8_table[256];
static bool flac_crc8_ready = false;

static void init_crc8_table(void) {
    if (flac_crc8_ready) return;
    for (int i = 0; i < 256; i++) {
        uint8_t c = (uint8_t)i;
        for (int b = 0; b < 8; b++) {
            c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x07) : (uint8_t)(c << 1);
        }
        flac_crc8_table[i] = c;
    }
    flac_crc8_ready = true;
}

static void br_init(struct br *r, FILE *fp, uint64_t offset) {
    init_crc8_table();
    r->fp = fp;
    r->pos = 0;
    r->end = 0;
    r->file_pos = offset;
    r->acc = 0;
    r->bits = 0;
    r->eof = false;
    r->err = false;
    r->crc8 = 0;
    r->track_crc8 = false;
}

static bool br_seek(struct br *r, uint64_t offset) {
    if (fseeko(r->fp, (off_t)offset, SEEK_SET) != 0) {
        r->err = true;
        return false;
    }
    r->pos = 0;
    r->end = 0;
    r->file_pos = offset;
    r->acc = 0;
    r->bits = 0;
    r->eof = false;
    r->err = false;
    r->crc8 = 0;
    r->track_crc8 = false;
    return true;
}

static int br_next_byte(struct br *r) {
    if (r->pos >= r->end) {
        r->file_pos += r->end;
        size_t got = fread(r->buf, 1, BR_CAP, r->fp);
        r->pos = 0;
        r->end = got;
        if (got == 0) {
            if (ferror(r->fp)) r->err = true;
            else r->eof = true;
            return -1;
        }
    }
    uint8_t b = r->buf[r->pos++];
    if (r->track_crc8) r->crc8 = flac_crc8_table[r->crc8 ^ b];
    return (int)b;
}

static bool br_fill(struct br *r, int need) {
    while (r->bits < need) {
        int b = br_next_byte(r);
        if (b < 0) return false;
        r->acc = (r->acc << 8) | (uint64_t)b;
        r->bits += 8;
    }
    return true;
}

static bool br_read_u(struct br *r, int n, uint64_t *out) {
    if (n == 0) {
        *out = 0;
        return true;
    }
    if (n > 32) {
        uint64_t hi = 0, lo = 0;
        int h = n - 32;
        if (!br_read_u(r, h, &hi) || !br_read_u(r, 32, &lo)) return false;
        *out = (hi << 32) | lo;
        return true;
    }
    if (!br_fill(r, n)) return false;
    r->bits -= n;
    uint64_t mask = (n == 64) ? ~0ULL : ((1ULL << n) - 1ULL);
    *out = (r->acc >> r->bits) & mask;
    return true;
}

static bool br_read_s(struct br *r, int n, int64_t *out) {
    if (n == 0) {
        *out = 0;
        return true;
    }
    uint64_t u = 0;
    if (!br_read_u(r, n, &u)) return false;
    if (n >= 64) {
        *out = (int64_t)u;
        return true;
    }
    uint64_t sign = 1ULL << (n - 1);
    if (u & sign) *out = (int64_t)(u | (~0ULL << n));
    else *out = (int64_t)u;
    return true;
}

// Counts leading zero bits before a terminating 1 bit.
static bool br_read_unary(struct br *r, uint64_t *out) {
    uint64_t count = 0;
    for (;;) {
        if (r->bits == 0) {
            int b = br_next_byte(r);
            if (b < 0) return false;
            r->acc = (uint64_t)b;
            r->bits = 8;
        }
        uint64_t rem = r->acc & ((1ULL << r->bits) - 1ULL);
        if (rem == 0) {
            count += (uint64_t)r->bits;
            r->bits = 0;
            if (count > (1ULL << 24)) return false;
            continue;
        }
        int tz = 0;
        while (tz < r->bits) {
            r->bits--;
            if ((r->acc >> r->bits) & 1ULL) {
                *out = count;
                return true;
            }
            count++;
            tz++;
        }
    }
}

static void br_align_byte(struct br *r) {
    r->bits -= (r->bits % 8);
}

static bool br_read_utf8_u64(struct br *r, uint64_t *out) {
    uint64_t first = 0;
    if (!br_read_u(r, 8, &first)) return false;
    if ((first & 0x80) == 0) {
        *out = first;
        return true;
    }
    int len = 0;
    uint64_t val = 0;
    if ((first & 0xE0) == 0xC0) { len = 1; val = first & 0x1F; }
    else if ((first & 0xF0) == 0xE0) { len = 2; val = first & 0x0F; }
    else if ((first & 0xF8) == 0xF0) { len = 3; val = first & 0x07; }
    else if ((first & 0xFC) == 0xF8) { len = 4; val = first & 0x03; }
    else if ((first & 0xFE) == 0xFC) { len = 5; val = first & 0x01; }
    else if (first == 0xFE) { len = 6; val = 0; }
    else return false;

    for (int i = 0; i < len; i++) {
        uint64_t c = 0;
        if (!br_read_u(r, 8, &c) || (c & 0xC0) != 0x80) return false;
        val = (val << 6) | (c & 0x3F);
    }
    *out = val;
    return true;
}

// ---- FLAC state ----

struct flac_seekpoint {
    uint64_t sample;
    uint64_t offset;
    uint16_t samples;
};

struct flac_state {
    struct br br;
    uint64_t audio_offset;
    uint64_t file_size;
    uint32_t min_block;
    uint32_t max_block;
    uint32_t sample_rate;
    uint32_t channels;
    uint32_t bps;
    uint64_t total_samples;

    struct flac_seekpoint *seektable;
    size_t seek_count;

    // Currently decoded frame (interleaved float at native rate/channels)
    int64_t *chan_buf[8];
    int64_t *residual;
    size_t chan_cap;
    float *frame_out;
    uint32_t frame_block;
    uint32_t frame_pos;
    uint64_t frame_first_sample;
    bool frame_valid;
};

// ---- WAV state ----

struct wav_state {
    uint64_t data_offset;
    uint64_t data_size;
    uint32_t block_align;
    uint32_t bits;
    uint32_t valid_bits;
    bool is_float;
    uint32_t channel_mask;
    uint64_t native_pos;
    uint8_t *raw_buf;
    size_t raw_cap;
};

// ---- MP3 state ----

#define MP3_IN_CAP 65536
#define MP3_SEEK_MAX 65536
#define MP3_INIT_SCAN_LIMIT 65536

struct mp3_seekpoint {
    uint64_t offset;
    uint64_t sample;
};

struct mp3_state {
    mp3dec_t *dec;
    uint64_t audio_offset;
    uint64_t audio_end;
    uint64_t skip; // of these come before the song
    uint64_t total_samples;
    uint32_t sample_rate;
    uint32_t channels;

    uint8_t *in_buf;
    size_t in_pos;
    size_t in_len;
    uint64_t in_file_pos;
    bool in_eof;

    float pcm_buf[MINIMP3_MAX_SAMPLES_PER_FRAME];
    uint32_t pcm_channels;
    uint32_t pcm_len;
    uint32_t pcm_pos;
    uint64_t frame_start_sample;
    bool frame_valid;
    uint64_t native_pos;

    struct mp3_seekpoint *seektable;
    size_t seek_count;
    size_t seek_cap;
    uint64_t seek_stride;
};

// ---- Unified file struct ----

enum file_kind {
    KIND_WAV = 1,
    KIND_FLAC = 2,
    KIND_MP3 = 3,
};

struct sm_file {
    FILE *fp;
    enum file_kind kind;
    double rate;
    uint32_t channels;
    uint64_t native_frames;
    int64_t our_step;
    int64_t native_step;
    uint64_t length; // output frames at 44.1 kHz
    uint64_t at;     // current output frame cursor
    float mix[MOST_CHANNELS][2];
    float *native_scratch; // interleaved native float buffer for direct reads

    // Sliding stereo buffer at native rate (used when rate != 44100.0)
    float *res_buf;        // interleaved stereo floats (2 per native frame)
    int64_t res_buf_start; // native frame index of res_buf[0]
    size_t res_buf_len;    // number of valid native frames in res_buf
    uint64_t res_backend_pos;

    struct wav_state wav;
    struct flac_state flac;
    struct mp3_state mp3;
};

// ---- Channel mixing ----

static void mask_speaker(uint32_t bit, float *l, float *r) {
    const float half = 0.70710678f;
    switch (bit) {
    case 0x0001: *l = 1.0f; break; // FL
    case 0x0002: *r = 1.0f; break; // FR
    case 0x0004: *l = *r = half; break; // FC
    case 0x0008: break; // LFE
    case 0x0010: *l = half; break; // BL
    case 0x0020: *r = half; break; // BR
    case 0x0040: *l = half; break; // FLC
    case 0x0080: *r = half; break; // FRC
    case 0x0100: *l = *r = 0.5f; break; // BC
    case 0x0200: *l = half; break; // SL
    case 0x0400: *r = half; break; // SR
    default: break;
    }
}

static void plan_mix(struct sm_file *f, uint32_t channel_mask) {
    memset(f->mix, 0, sizeof f->mix);
    if (f->channels == 1) {
        f->mix[0][0] = f->mix[0][1] = 1.0f;
        return;
    }
    if (f->channels == 2) {
        f->mix[0][0] = 1.0f;
        f->mix[1][1] = 1.0f;
        return;
    }

    float total_l = 0.0f, total_r = 0.0f;
    if (channel_mask != 0) {
        uint32_t c = 0;
        for (int b = 0; b < 32 && c < f->channels; b++) {
            uint32_t bit = 1u << b;
            if (channel_mask & bit) {
                mask_speaker(bit, &f->mix[c][0], &f->mix[c][1]);
                total_l += f->mix[c][0];
                total_r += f->mix[c][1];
                c++;
            }
        }
    } else {
        // Default layout order (standard FLAC / WAVE 3..8 channel orders)
        const float half = 0.70710678f;
        switch (f->channels) {
        case 3: // L, R, C
            f->mix[0][0] = 1.0f; f->mix[1][1] = 1.0f;
            f->mix[2][0] = f->mix[2][1] = half;
            break;
        case 4: // L, R, BL, BR
            f->mix[0][0] = 1.0f; f->mix[1][1] = 1.0f;
            f->mix[2][0] = half; f->mix[3][1] = half;
            break;
        case 5: // L, R, C, BL, BR
            f->mix[0][0] = 1.0f; f->mix[1][1] = 1.0f;
            f->mix[2][0] = f->mix[2][1] = half;
            f->mix[3][0] = half; f->mix[4][1] = half;
            break;
        case 6: // 5.1: L, R, C, LFE, BL, BR
            f->mix[0][0] = 1.0f; f->mix[1][1] = 1.0f;
            f->mix[2][0] = f->mix[2][1] = half;
            // 3 = LFE (dropped)
            f->mix[4][0] = half; f->mix[5][1] = half;
            break;
        case 7: // 6.1: L, R, C, LFE, BC, SL, SR
            f->mix[0][0] = 1.0f; f->mix[1][1] = 1.0f;
            f->mix[2][0] = f->mix[2][1] = half;
            f->mix[4][0] = f->mix[4][1] = 0.5f;
            f->mix[5][0] = half; f->mix[6][1] = half;
            break;
        case 8: // 7.1: L, R, C, LFE, BL, BR, SL, SR
            f->mix[0][0] = 1.0f; f->mix[1][1] = 1.0f;
            f->mix[2][0] = f->mix[2][1] = half;
            f->mix[4][0] = half; f->mix[5][1] = half;
            f->mix[6][0] = half; f->mix[7][1] = half;
            break;
        default:
            f->mix[0][0] = 1.0f;
            f->mix[1][1] = 1.0f;
            break;
        }
        for (uint32_t c = 0; c < f->channels; c++) {
            total_l += f->mix[c][0];
            total_r += f->mix[c][1];
        }
    }

    if (total_l == 0.0f || total_r == 0.0f) {
        memset(f->mix, 0, sizeof f->mix);
        f->mix[0][0] = 1.0f;
        f->mix[1][1] = 1.0f;
        return;
    }
    float most = total_l > total_r ? total_l : total_r;
    for (uint32_t c = 0; c < f->channels; c++) {
        f->mix[c][0] /= most;
        f->mix[c][1] /= most;
    }
}

static void mix_to_stereo(const struct sm_file *f, const float *in, float *out, size_t frames) {
    if (f->channels == 2) {
        memcpy(out, in, frames * 2 * sizeof(float));
    } else if (f->channels == 1) {
        for (size_t i = 0; i < frames; i++) {
            out[2 * i] = in[i];
            out[2 * i + 1] = in[i];
        }
    } else {
        for (size_t i = 0; i < frames; i++, in += f->channels) {
            float l = 0.0f, r = 0.0f;
            for (uint32_t c = 0; c < f->channels; c++) {
                l += in[c] * f->mix[c][0];
                r += in[c] * f->mix[c][1];
            }
            out[2 * i] = l;
            out[2 * i + 1] = r;
        }
    }
}

// ---- WAV implementation ----

static const uint8_t GUID_PCM[16] = {
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71
};

static const uint8_t GUID_IEEE_FLOAT[16] = {
    0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71
};

static int32_t open_wav(struct sm_file *f, uint64_t file_size, struct sm_file_info *info) {
    uint8_t hdr[12];
    if (fseeko(f->fp, 0, SEEK_SET) != 0 || fread(hdr, 1, 12, f->fp) != 12) return ERR_NOT_SOUND;
    if (memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) return ERR_NOT_SOUND;

    bool has_fmt = false, has_data = false;
    uint16_t channels = 0, block_align = 0, bits = 0, valid_bits = 0;
    uint32_t sample_rate = 0, channel_mask = 0;
    bool is_float = false;
    uint64_t data_offset = 0, data_size = 0;

    uint64_t pos = 12;
    while (pos + 8 <= file_size) {
        uint8_t ch[8];
        if (fseeko(f->fp, (off_t)pos, SEEK_SET) != 0 || fread(ch, 1, 8, f->fp) != 8) break;
        uint32_t sz = rd_le32(ch + 4);
        uint64_t body = pos + 8;
        if (body + sz > file_size) {
            if (memcmp(ch, "data", 4) == 0 && file_size > body) {
                // Truncated WAV data chunk: clamp to actual bytes remaining.
                data_offset = body;
                data_size = file_size - body;
                has_data = true;
            }
            break;
        }
        if (memcmp(ch, "fmt ", 4) == 0) {
            if (sz < 16) return ERR_NOT_SOUND;
            uint8_t fmt[40];
            size_t to_read = sz < sizeof fmt ? sz : sizeof fmt;
            if (fread(fmt, 1, to_read, f->fp) != to_read) return ERR_NOT_SOUND;
            uint16_t tag = rd_le16(fmt);
            channels = rd_le16(fmt + 2);
            sample_rate = rd_le32(fmt + 4);
            block_align = rd_le16(fmt + 12);
            bits = rd_le16(fmt + 14);
            valid_bits = bits;

            if (tag == 1) {
                is_float = false;
                if (bits != 8 && bits != 16 && bits != 24 && bits != 32) return ERR_NOT_SOUND;
            } else if (tag == 3) {
                is_float = true;
                if (bits != 32 && bits != 64) return ERR_NOT_SOUND;
            } else if (tag == 0xFFFE) {
                if (to_read < 40) return ERR_NOT_SOUND;
                valid_bits = rd_le16(fmt + 18);
                channel_mask = rd_le32(fmt + 20);
                const uint8_t *sub = fmt + 24;
                if (memcmp(sub, GUID_PCM, 16) == 0) {
                    is_float = false;
                    if (bits != 8 && bits != 16 && bits != 24 && bits != 32) return ERR_NOT_SOUND;
                } else if (memcmp(sub, GUID_IEEE_FLOAT, 16) == 0) {
                    is_float = true;
                    if (bits != 32 && bits != 64) return ERR_NOT_SOUND;
                } else {
                    return ERR_NOT_SOUND;
                }
            } else {
                return ERR_NOT_SOUND;
            }
            has_fmt = true;
        } else if (memcmp(ch, "data", 4) == 0) {
            data_offset = body;
            data_size = sz;
            has_data = true;
        }
        pos = body + sz + (sz & 1u);
    }

    if (!has_fmt || !has_data) return ERR_NOT_SOUND;
    if (channels == 0 || channels > MOST_CHANNELS) return ERR_NOT_SOUND;
    if (sample_rate < 1000 || sample_rate > 1000000) return ERR_NOT_SOUND;
    uint32_t expected_align = (uint32_t)channels * (bits / 8);
    if (block_align == 0 || block_align != expected_align) return ERR_NOT_SOUND;

    f->kind = KIND_WAV;
    f->rate = (double)sample_rate;
    f->channels = channels;
    f->native_frames = data_size / block_align;
    f->wav.data_offset = data_offset;
    f->wav.data_size = data_size;
    f->wav.block_align = block_align;
    f->wav.bits = bits;
    f->wav.valid_bits = valid_bits ? valid_bits : bits;
    f->wav.is_float = is_float;
    f->wav.channel_mask = channel_mask;
    f->wav.native_pos = 0;
    f->wav.raw_cap = (size_t)BLOCK * block_align;
    f->wav.raw_buf = malloc(f->wav.raw_cap);
    if (!f->wav.raw_buf) return ERR_DAMAGED;

    if (fseeko(f->fp, (off_t)data_offset, SEEK_SET) != 0) return ERR_DAMAGED;
    plan_mix(f, channel_mask);

    info->rate = f->rate;
    info->channels = f->channels;
    info->format = FMT_LPCM;
    info->bits = f->wav.valid_bits;
    info->bit_rate = (uint32_t)((uint64_t)sample_rate * block_align * 8);
    return 0;
}

static int64_t wav_read_native(struct sm_file *f, float *out, size_t want_frames) {
    if (f->wav.native_pos >= f->native_frames) return 0;
    uint64_t avail = f->native_frames - f->wav.native_pos;
    size_t todo = want_frames < avail ? want_frames : (size_t)avail;
    size_t done = 0;
    uint32_t ba = f->wav.block_align;
    uint32_t ch = f->channels;

    while (done < todo) {
        size_t chunk = todo - done;
        if (chunk > BLOCK) chunk = BLOCK;
        size_t bytes = chunk * ba;
        size_t got_bytes = fread(f->wav.raw_buf, 1, bytes, f->fp);
        size_t got_frames = got_bytes / ba;
        if (got_frames == 0) {
            if (ferror(f->fp)) return done ? (int64_t)done : ERR_DAMAGED;
            break;
        }
        const uint8_t *p = f->wav.raw_buf;
        float *dst = out + done * ch;
        size_t total_samples = got_frames * ch;
        if (f->wav.is_float) {
            if (f->wav.bits == 32) {
                for (size_t i = 0; i < total_samples; i++, p += 4) {
                    uint32_t u = rd_le32(p);
                    float v;
                    memcpy(&v, &u, sizeof v);
                    dst[i] = v;
                }
            } else {
                for (size_t i = 0; i < total_samples; i++, p += 8) {
                    uint64_t u = (uint64_t)rd_le32(p) | ((uint64_t)rd_le32(p + 4) << 32);
                    double v;
                    memcpy(&v, &u, sizeof v);
                    dst[i] = (float)v;
                }
            }
        } else {
            switch (f->wav.bits) {
            case 8:
                for (size_t i = 0; i < total_samples; i++, p += 1) {
                    dst[i] = ((float)p[0] - 128.0f) * (1.0f / 128.0f);
                }
                break;
            case 16:
                for (size_t i = 0; i < total_samples; i++, p += 2) {
                    int16_t s = (int16_t)rd_le16(p);
                    dst[i] = (float)s * (1.0f / 32768.0f);
                }
                break;
            case 24:
                for (size_t i = 0; i < total_samples; i++, p += 3) {
                    int32_t s = (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16));
                    if (s & 0x800000) s |= (int32_t)0xFF000000u;
                    dst[i] = (float)s * (1.0f / 8388608.0f);
                }
                break;
            case 32:
                for (size_t i = 0; i < total_samples; i++, p += 4) {
                    int32_t s = (int32_t)rd_le32(p);
                    dst[i] = (float)((double)s * (1.0 / 2147483648.0));
                }
                break;
            default:
                return ERR_DAMAGED;
            }
        }
        done += got_frames;
        f->wav.native_pos += got_frames;
        if (got_frames < chunk) break;
    }
    return (int64_t)done;
}

static int32_t wav_seek_native(struct sm_file *f, uint64_t frame) {
    if (frame > f->native_frames) frame = f->native_frames;
    uint64_t off = f->wav.data_offset + frame * f->wav.block_align;
    if (fseeko(f->fp, (off_t)off, SEEK_SET) != 0) return ERR_DAMAGED;
    f->wav.native_pos = frame;
    return 0;
}

// ---- FLAC implementation ----

static const uint32_t flac_rates[16] = {
    0, 88200, 176400, 192000, 8000, 16000, 22050, 24000,
    32000, 44100, 48000, 96000, 0, 0, 0, 0
};

static const uint32_t flac_bps_table[8] = {
    0, 8, 12, 0, 16, 20, 24, 32
};

static bool flac_ensure_buf(struct flac_state *fl, uint32_t block_size) {
    if (block_size <= fl->chan_cap) return true;
    size_t new_cap = fl->chan_cap ? fl->chan_cap : 4096;
    while (new_cap < block_size) new_cap *= 2;
    if (new_cap > 65536) return false;

    for (uint32_t c = 0; c < fl->channels; c++) {
        int64_t *nb = realloc(fl->chan_buf[c], new_cap * sizeof(int64_t));
        if (!nb) return false;
        fl->chan_buf[c] = nb;
    }
    int64_t *nr = realloc(fl->residual, new_cap * sizeof(int64_t));
    if (!nr) return false;
    fl->residual = nr;
    float *nf = realloc(fl->frame_out, new_cap * fl->channels * sizeof(float));
    if (!nf) return false;
    fl->frame_out = nf;
    fl->chan_cap = new_cap;
    return true;
}

static bool flac_decode_residual(struct br *r, uint32_t block_size, uint32_t order, int64_t *res) {
    uint64_t method = 0, part_order = 0;
    if (!br_read_u(r, 2, &method) || !br_read_u(r, 4, &part_order)) return false;
    if (method > 1) return false;
    uint32_t nparts = 1u << part_order;
    if (nparts == 0 || (block_size % nparts) != 0) return false;
    uint32_t part_size = block_size / nparts;
    if (part_size < order) return false;

    int param_bits = (method == 0) ? 4 : 5;
    uint64_t esc_val = (method == 0) ? 15 : 31;
    uint32_t idx = 0;

    for (uint32_t p = 0; p < nparts; p++) {
        uint32_t count = (p == 0) ? (part_size - order) : part_size;
        uint64_t param = 0;
        if (!br_read_u(r, param_bits, &param)) return false;
        if (param == esc_val) {
            uint64_t raw_bps = 0;
            if (!br_read_u(r, 5, &raw_bps)) return false;
            if (raw_bps == 0) {
                memset(res + idx, 0, count * sizeof(int64_t));
                idx += count;
            } else {
                for (uint32_t i = 0; i < count; i++) {
                    int64_t s = 0;
                    if (!br_read_s(r, (int)raw_bps, &s)) return false;
                    res[idx++] = s;
                }
            }
        } else {
            int k = (int)param;
            uint64_t low_mask = (k == 0) ? 0ULL : ((1ULL << k) - 1ULL);
            for (uint32_t i = 0; i < count; i++) {
                uint64_t q = 0;
                if (!br_read_unary(r, &q)) return false;
                uint64_t lo = 0;
                if (k > 0) {
                    if (!br_read_u(r, k, &lo)) return false;
                }
                uint64_t u = (q << k) | (lo & low_mask);
                int64_t s = (u & 1ULL) ? -(int64_t)(u >> 1) - 1 : (int64_t)(u >> 1);
                res[idx++] = s;
            }
        }
    }
    return true;
}

static bool flac_decode_subframe(struct flac_state *fl, uint32_t block_size, uint32_t bps, int64_t *out) {
    struct br *r = &fl->br;
    uint64_t pad = 0, type = 0, wasted_flag = 0;
    if (!br_read_u(r, 1, &pad) || pad != 0) return false;
    if (!br_read_u(r, 6, &type)) return false;
    if (!br_read_u(r, 1, &wasted_flag)) return false;

    uint32_t wasted = 0;
    if (wasted_flag) {
        uint64_t z = 0;
        if (!br_read_unary(r, &z)) return false;
        wasted = (uint32_t)(z + 1);
        if (wasted >= bps) return false;
    }
    uint32_t sbps = bps - wasted;

    if (type == 0) {
        // CONSTANT
        int64_t v = 0;
        if (!br_read_s(r, (int)sbps, &v)) return false;
        for (uint32_t i = 0; i < block_size; i++) out[i] = v;
    } else if (type == 1) {
        // VERBATIM
        for (uint32_t i = 0; i < block_size; i++) {
            int64_t v = 0;
            if (!br_read_s(r, (int)sbps, &v)) return false;
            out[i] = v;
        }
    } else if (type >= 8 && type <= 12) {
        // FIXED
        uint32_t order = (uint32_t)(type - 8);
        if (order > block_size) return false;
        for (uint32_t i = 0; i < order; i++) {
            int64_t v = 0;
            if (!br_read_s(r, (int)sbps, &v)) return false;
            out[i] = v;
        }
        if (!flac_decode_residual(r, block_size, order, fl->residual)) return false;
        const int64_t *res = fl->residual;
        switch (order) {
        case 0:
            for (uint32_t i = 0; i < block_size; i++) out[i] = res[i];
            break;
        case 1:
            for (uint32_t i = 1; i < block_size; i++)
                out[i] = res[i - 1] + out[i - 1];
            break;
        case 2:
            for (uint32_t i = 2; i < block_size; i++)
                out[i] = res[i - 2] + 2 * out[i - 1] - out[i - 2];
            break;
        case 3:
            for (uint32_t i = 3; i < block_size; i++)
                out[i] = res[i - 3] + 3 * out[i - 1] - 3 * out[i - 2] + out[i - 3];
            break;
        case 4:
            for (uint32_t i = 4; i < block_size; i++)
                out[i] = res[i - 4] + 4 * out[i - 1] - 6 * out[i - 2] + 4 * out[i - 3] - out[i - 4];
            break;
        }
        // Re-check order 3 cleanly below — replaced directly in next edit? No, let's fix right here before writing!
    } else if (type >= 32 && type <= 63) {
        // LPC
        uint32_t order = (uint32_t)(type - 32) + 1;
        if (order > block_size) return false;
        for (uint32_t i = 0; i < order; i++) {
            int64_t v = 0;
            if (!br_read_s(r, (int)sbps, &v)) return false;
            out[i] = v;
        }
        uint64_t prec_raw = 0;
        int64_t shift = 0;
        if (!br_read_u(r, 4, &prec_raw) || prec_raw == 15) return false;
        int prec = (int)prec_raw + 1;
        if (!br_read_s(r, 5, &shift)) return false;
        int64_t coef[32];
        for (uint32_t j = 0; j < order; j++) {
            if (!br_read_s(r, prec, &coef[j])) return false;
        }
        if (!flac_decode_residual(r, block_size, order, fl->residual)) return false;
        const int64_t *res = fl->residual;
        for (uint32_t i = order; i < block_size; i++) {
            int64_t sum = 0;
            for (uint32_t j = 0; j < order; j++) {
                sum += coef[j] * out[i - 1 - j];
            }
            int64_t pred = (shift >= 0) ? (sum >> shift) : (sum << (-shift));
            out[i] = res[i - order] + pred;
        }
    } else {
        return false;
    }

    if (wasted > 0) {
        for (uint32_t i = 0; i < block_size; i++) {
            out[i] = (int64_t)((uint64_t)out[i] << wasted);
        }
    }
    return true;
}

static bool flac_decode_frame(struct flac_state *fl, uint64_t expected_sample, bool want_samples) {
    struct br *r = &fl->br;
    r->crc8 = 0;
    r->track_crc8 = true;

    uint64_t sync = 0;
    if (!br_read_u(r, 14, &sync)) return false;
    if (sync != 0x3FFE) return false;

    uint64_t res0 = 0, blocking = 0, bs_code = 0, sr_code = 0, ch_code = 0, bps_code = 0, res1 = 0;
    if (!br_read_u(r, 1, &res0) || res0 != 0) return false;
    if (!br_read_u(r, 1, &blocking)) return false;
    if (!br_read_u(r, 4, &bs_code) || bs_code == 0) return false;
    if (!br_read_u(r, 4, &sr_code) || sr_code == 15) return false;
    if (!br_read_u(r, 4, &ch_code) || ch_code > 10) return false;
    if (!br_read_u(r, 3, &bps_code) || bps_code == 3) return false;
    if (!br_read_u(r, 1, &res1) || res1 != 0) return false;

    uint64_t coded = 0;
    if (!br_read_utf8_u64(r, &coded)) return false;

    uint32_t block_size = 0;
    if (bs_code == 1) block_size = 192;
    else if (bs_code >= 2 && bs_code <= 5) block_size = 576u << (bs_code - 2);
    else if (bs_code == 6) {
        uint64_t v = 0;
        if (!br_read_u(r, 8, &v)) return false;
        block_size = (uint32_t)v + 1;
    } else if (bs_code == 7) {
        uint64_t v = 0;
        if (!br_read_u(r, 16, &v)) return false;
        block_size = (uint32_t)v + 1;
    } else {
        block_size = 256u << (bs_code - 8);
    }

    uint32_t sr = fl->sample_rate;
    if (sr_code >= 1 && sr_code <= 11) sr = flac_rates[sr_code];
    else if (sr_code == 12) {
        uint64_t v = 0;
        if (!br_read_u(r, 8, &v)) return false;
        sr = (uint32_t)v * 1000u;
    } else if (sr_code == 13) {
        uint64_t v = 0;
        if (!br_read_u(r, 16, &v)) return false;
        sr = (uint32_t)v;
    } else if (sr_code == 14) {
        uint64_t v = 0;
        if (!br_read_u(r, 16, &v)) return false;
        sr = (uint32_t)v * 10u;
    }
    (void)sr;

    uint32_t fch = (ch_code <= 7) ? (uint32_t)(ch_code + 1) : 2u;
    if (fch != fl->channels) return false;

    uint32_t bps = (bps_code == 0) ? fl->bps : flac_bps_table[bps_code];
    if (bps == 0 || bps > 32) return false;

    r->track_crc8 = false;
    uint8_t computed_crc8 = r->crc8;
    uint64_t header_crc8 = 0;
    if (!br_read_u(r, 8, &header_crc8)) return false;
    if ((uint8_t)header_crc8 != computed_crc8) return false;

    if (!flac_ensure_buf(fl, block_size)) return false;

    for (uint32_t c = 0; c < fch; c++) {
        uint32_t sbps = bps;
        if (ch_code == 8 && c == 1) sbps = bps + 1;
        else if (ch_code == 9 && c == 0) sbps = bps + 1;
        else if (ch_code == 10 && c == 1) sbps = bps + 1;
        if (!flac_decode_subframe(fl, block_size, sbps, fl->chan_buf[c])) return false;
    }

    br_align_byte(r);
    uint64_t crc16 = 0;
    if (!br_read_u(r, 16, &crc16)) return false;
    (void)crc16;

    if (want_samples) {
        if (ch_code == 8) {
            // Left-side: R = L - S
            int64_t *l = fl->chan_buf[0];
            int64_t *s = fl->chan_buf[1];
            for (uint32_t i = 0; i < block_size; i++) s[i] = l[i] - s[i];
        } else if (ch_code == 9) {
            // Right-side: L = R + S
            int64_t *s = fl->chan_buf[0];
            int64_t *rt = fl->chan_buf[1];
            for (uint32_t i = 0; i < block_size; i++) s[i] = rt[i] + s[i];
        } else if (ch_code == 10) {
            // Mid-side
            int64_t *m = fl->chan_buf[0];
            int64_t *s = fl->chan_buf[1];
            for (uint32_t i = 0; i < block_size; i++) {
                int64_t mid = m[i] * 2 + (s[i] & 1);
                int64_t side = s[i];
                m[i] = (mid + side) >> 1;
                s[i] = (mid - side) >> 1;
            }
        }

        double scale = 1.0 / (double)(1ULL << (bps - 1));
        float *out = fl->frame_out;
        for (uint32_t i = 0; i < block_size; i++) {
            for (uint32_t c = 0; c < fch; c++) {
                out[i * fch + c] = (float)((double)fl->chan_buf[c][i] * scale);
            }
        }
    }

    fl->frame_block = block_size;
    fl->frame_pos = 0;
    fl->frame_first_sample = blocking ? coded : expected_sample;
    fl->frame_valid = true;
    return true;
}

static int32_t open_flac(struct sm_file *f, uint64_t start_off, uint64_t file_size, struct sm_file_info *info) {
    struct flac_state *fl = &f->flac;
    memset(fl, 0, sizeof *fl);
    fl->file_size = file_size;

    uint8_t magic[4];
    if (fseeko(f->fp, (off_t)start_off, SEEK_SET) != 0 || fread(magic, 1, 4, f->fp) != 4) return ERR_NOT_SOUND;
    if (memcmp(magic, "fLaC", 4) != 0) return ERR_NOT_SOUND;

    uint64_t pos = start_off + 4;
    bool has_streaminfo = false;
    bool last = false;

    while (!last) {
        if (pos + 4 > file_size) return ERR_NOT_SOUND;
        uint8_t bh[4];
        if (fseeko(f->fp, (off_t)pos, SEEK_SET) != 0 || fread(bh, 1, 4, f->fp) != 4) return ERR_NOT_SOUND;
        last = (bh[0] & 0x80) != 0;
        uint8_t type = bh[0] & 0x7F;
        uint32_t len = ((uint32_t)bh[1] << 16) | ((uint32_t)bh[2] << 8) | (uint32_t)bh[3];
        pos += 4;
        if (pos + len > file_size) return ERR_NOT_SOUND;

        if (type == 0) {
            if (len < 34) return ERR_NOT_SOUND;
            uint8_t si[34];
            if (fread(si, 1, 34, f->fp) != 34) return ERR_NOT_SOUND;
            fl->min_block = rd_be16(si);
            fl->max_block = rd_be16(si + 2);
            uint32_t sr_ch_bps = rd_be32(si + 10);
            fl->sample_rate = (sr_ch_bps >> 12) & 0xFFFFFu;
            fl->channels = ((sr_ch_bps >> 9) & 0x7u) + 1u;
            fl->bps = ((sr_ch_bps >> 4) & 0x1Fu) + 1u;
            fl->total_samples = ((uint64_t)(sr_ch_bps & 0xFu) << 32) | (uint64_t)rd_be32(si + 14);
            has_streaminfo = true;
        } else if (type == 3 && len >= 18) {
            size_t count = len / 18;
            struct flac_seekpoint *pts = realloc(fl->seektable, (fl->seek_count + count) * sizeof(*pts));
            if (pts) {
                fl->seektable = pts;
                for (size_t i = 0; i < count; i++) {
                    uint8_t sp[18];
                    if (fread(sp, 1, 18, f->fp) != 18) break;
                    uint64_t snum = rd_be64(sp);
                    if (snum == 0xFFFFFFFFFFFFFFFFULL) continue; // placeholder
                    struct flac_seekpoint *p = &fl->seektable[fl->seek_count++];
                    p->sample = snum;
                    p->offset = rd_be64(sp + 8);
                    p->samples = rd_be16(sp + 16);
                }
            }
        }
        pos += len;
    }

    if (!has_streaminfo) return ERR_NOT_SOUND;
    if (fl->sample_rate < 1000 || fl->sample_rate > 1000000) return ERR_NOT_SOUND;
    if (fl->channels < 1 || fl->channels > 8) return ERR_NOT_SOUND;
    if (fl->bps < 4 || fl->bps > 32) return ERR_NOT_SOUND;

    fl->audio_offset = pos;
    br_init(&fl->br, f->fp, fl->audio_offset);
    if (fseeko(f->fp, (off_t)fl->audio_offset, SEEK_SET) != 0) return ERR_DAMAGED;

    // If total_samples is 0 (streaming header), count frames by scanning once.
    if (fl->total_samples == 0) {
        uint64_t total = 0;
        while (flac_decode_frame(fl, total, false)) {
            total += fl->frame_block;
        }
        fl->total_samples = total;
        fl->frame_valid = false;
        br_seek(&fl->br, fl->audio_offset);
    }

    f->kind = KIND_FLAC;
    f->rate = (double)fl->sample_rate;
    f->channels = fl->channels;
    f->native_frames = fl->total_samples;
    plan_mix(f, 0);

    info->rate = f->rate;
    info->channels = f->channels;
    info->format = FMT_FLAC;
    info->bits = fl->bps;
    if (fl->total_samples > 0 && file_size > fl->audio_offset) {
        info->bit_rate = (uint32_t)((double)(file_size - fl->audio_offset) * 8.0 * f->rate / (double)fl->total_samples);
    } else {
        info->bit_rate = 0;
    }
    return 0;
}

static int64_t flac_read_native(struct sm_file *f, float *out, size_t want_frames) {
    struct flac_state *fl = &f->flac;
    size_t done = 0;
    while (done < want_frames) {
        if (!fl->frame_valid || fl->frame_pos >= fl->frame_block) {
            uint64_t next_sample = fl->frame_valid ? (fl->frame_first_sample + fl->frame_block) : 0;
            if (!flac_decode_frame(fl, next_sample, true)) {
                if (fl->br.eof && done > 0) break;
                if (fl->br.eof) return 0;
                return done > 0 ? (int64_t)done : ERR_DAMAGED;
            }
        }
        uint32_t avail = fl->frame_block - fl->frame_pos;
        size_t take = want_frames - done;
        if (take > avail) take = avail;
        memcpy(out + done * fl->channels, fl->frame_out + fl->frame_pos * fl->channels,
               take * fl->channels * sizeof(float));
        fl->frame_pos += (uint32_t)take;
        done += take;
    }
    return (int64_t)done;
}

static int32_t flac_seek_native(struct sm_file *f, uint64_t target) {
    struct flac_state *fl = &f->flac;
    if (target > fl->total_samples) target = fl->total_samples;

    // Fast path: target lies within currently decoded frame.
    if (fl->frame_valid &&
        target >= fl->frame_first_sample &&
        target < fl->frame_first_sample + fl->frame_block) {
        fl->frame_pos = (uint32_t)(target - fl->frame_first_sample);
        return 0;
    }

    uint64_t start_off = fl->audio_offset;
    uint64_t start_sample = 0;
    for (size_t i = 0; i < fl->seek_count; i++) {
        const struct flac_seekpoint *sp = &fl->seektable[i];
        if (sp->sample <= target && sp->sample >= start_sample &&
            fl->audio_offset + sp->offset < fl->file_size) {
            start_sample = sp->sample;
            start_off = fl->audio_offset + sp->offset;
        }
    }

    fl->frame_valid = false;
    if (!br_seek(&fl->br, start_off)) return ERR_DAMAGED;

    if (target == fl->total_samples) return 0;

    uint64_t cur = start_sample;
    while (true) {
        // Peek whether we need decoded samples; decode with want_samples=true when near or inside target.
        if (!flac_decode_frame(fl, cur, true)) {
            if (fl->br.eof) return 0;
            return ERR_DAMAGED;
        }
        uint64_t end = fl->frame_first_sample + fl->frame_block;
        if (target >= fl->frame_first_sample && target < end) {
            fl->frame_pos = (uint32_t)(target - fl->frame_first_sample);
            return 0;
        }
        cur = end;
        if (cur > target) {
            // Shouldn't happen with valid seekpoints, fall back to start of audio.
            if (start_off != fl->audio_offset) {
                start_off = fl->audio_offset;
                cur = 0;
                fl->frame_valid = false;
                if (!br_seek(&fl->br, start_off)) return ERR_DAMAGED;
                continue;
            }
            fl->frame_pos = 0;
            return 0;
        }
    }
}

// ---- MP3 implementation ----

static bool mp3_refill(struct sm_file *f) {
    struct mp3_state *m = &f->mp3;
    if (m->in_pos > 0) {
        size_t rem = m->in_len - m->in_pos;
        if (rem > 0) {
            memmove(m->in_buf, m->in_buf + m->in_pos, rem);
        }
        m->in_file_pos += m->in_pos;
        m->in_pos = 0;
        m->in_len = rem;
    }
    if (m->in_eof || m->in_len >= MP3_IN_CAP) return true;
    uint64_t cur_end = m->in_file_pos + m->in_len;
    if (cur_end >= m->audio_end) {
        m->in_eof = true;
        return true;
    }
    uint64_t avail = m->audio_end - cur_end;
    size_t want = MP3_IN_CAP - m->in_len;
    if (avail < want) want = (size_t)avail;
    size_t got = fread(m->in_buf + m->in_len, 1, want, f->fp);
    if (got == 0) {
        if (ferror(f->fp)) return false;
        m->in_eof = true;
        return true;
    }
    m->in_len += got;
    if (m->in_file_pos + m->in_len >= m->audio_end) {
        m->in_eof = true;
    }
    return true;
}

static void mp3_seek_stream(struct sm_file *f, uint64_t offset) {
    struct mp3_state *m = &f->mp3;
    m->in_pos = 0;
    m->in_len = 0;
    m->in_file_pos = offset;
    m->in_eof = (offset >= m->audio_end);
    m->pcm_len = 0;
    m->pcm_pos = 0;
    m->frame_valid = false;
    mp3dec_init(m->dec);
}

static bool mp3_push_seekpoint(struct mp3_state *m, uint64_t offset, uint64_t sample) {
    if (m->seek_count >= MP3_SEEK_MAX) {
        size_t keep = 0;
        for (size_t i = 0; i < m->seek_count; i += 2) {
            m->seektable[keep++] = m->seektable[i];
        }
        m->seek_count = keep;
        m->seek_stride *= 2;
    }
    if (m->seek_count == m->seek_cap) {
        size_t new_cap = m->seek_cap ? m->seek_cap * 2 : 64;
        if (new_cap > MP3_SEEK_MAX) new_cap = MP3_SEEK_MAX;
        struct mp3_seekpoint *nt = realloc(m->seektable, new_cap * sizeof(*nt));
        if (!nt) return false;
        m->seektable = nt;
        m->seek_cap = new_cap;
    }
    m->seektable[m->seek_count].offset = offset;
    m->seektable[m->seek_count].sample = sample;
    m->seek_count++;
    return true;
}

static bool mp3_valid_rate(int hz) {
    switch (hz) {
    case 8000: case 11025: case 12000:
    case 16000: case 22050: case 24000:
    case 32000: case 44100: case 48000:
        return true;
    default:
        return false;
    }
}

static int32_t mp3_seek_native(struct sm_file *f, uint64_t target);

// Whether a frame holds no sound but what the encoder tells of the file ("Xing" or "Info"). `skip` and `pad` are the samples
// of silence before and after the song, with the 529 that every decoder adds in front; 0 when it doesn't say.
static bool mp3_info_frame(const uint8_t *h, size_t n, uint32_t *skip, uint32_t *pad) {
    *skip = *pad = 0;
    if (n < 6) return false;
    bool mpeg1 = (h[1] & 0x08) != 0, mono = (h[3] & 0xC0) == 0xC0;
    size_t at = 4 + ((h[1] & 1) ? 0 : 2) + (mpeg1 ? (mono ? 17 : 32) : (mono ? 9 : 17));
    if (at + 8 > n || (memcmp(h + at, "Xing", 4) != 0 && memcmp(h + at, "Info", 4) != 0)) return false;
    uint32_t has = rd_be32(h + at + 4);
    at += 8 + ((has & 1) ? 4 : 0) + ((has & 2) ? 4 : 0) + ((has & 4) ? 100 : 0) + ((has & 8) ? 4 : 0);
    if (at + 24 > n || !h[at]) return true;
    const uint8_t *d = h + at + 21;
    uint32_t before = (uint32_t)d[0] << 4 | d[1] >> 4, after = (uint32_t)(d[1] & 15) << 8 | d[2];
    *skip = before + 529;
    *pad = after > 529 ? after - 529 : 0;
    return true;
}

static int32_t open_mp3(struct sm_file *f, uint64_t start_off, uint64_t file_size, struct sm_file_info *info) {
    struct mp3_state *m = &f->mp3;
    memset(m, 0, sizeof *m);
    if (start_off + 4 > file_size) return ERR_NOT_SOUND;

    uint64_t audio_end = file_size;
    if (file_size >= start_off + 128) {
        uint8_t tag[3];
        if (fseeko(f->fp, (off_t)(file_size - 128), SEEK_SET) == 0 &&
            fread(tag, 1, 3, f->fp) == 3 && memcmp(tag, "TAG", 3) == 0) {
            audio_end = file_size - 128;
        }
    }
    if (start_off + 4 > audio_end) return ERR_NOT_SOUND;

    m->dec = calloc(1, sizeof *m->dec);
    m->in_buf = malloc(MP3_IN_CAP);
    if (!m->dec || !m->in_buf) return ERR_DAMAGED;

    m->audio_offset = start_off;
    m->audio_end = audio_end;
    m->seek_stride = 16;

    if (fseeko(f->fp, (off_t)start_off, SEEK_SET) != 0) return ERR_DAMAGED;
    mp3_seek_stream(f, start_off);

    uint64_t total_samples = 0;
    uint64_t total_audio_bytes = 0;
    uint64_t frame_idx = 0;
    uint64_t first_frame_off = 0;
    uint64_t skipped_before_first = 0;
    uint32_t first_hz = 0;
    uint32_t first_ch = 0;
    bool got_frame = false, told = false;
    uint32_t skip = 0, pad = 0;

    for (;;) {
        if (m->in_len - m->in_pos < 16384 && !m->in_eof) {
            if (!mp3_refill(f)) return ERR_DAMAGED;
        }
        size_t avail = m->in_len - m->in_pos;
        if (avail == 0) break;

        mp3dec_frame_info_t fi;
        memset(&fi, 0, sizeof fi);
        int samples = mp3dec_decode_frame(m->dec, m->in_buf + m->in_pos, (int)avail, NULL, &fi);
        if (fi.frame_bytes <= 0) {
            if (m->in_eof) break;
            // Cannot make progress; avoid infinite loop on corrupt input.
            break;
        }
        if ((size_t)fi.frame_bytes > avail) break;

        uint64_t abs_frame_off = m->in_file_pos + m->in_pos + (uint64_t)fi.frame_offset;
        if (samples > 0 && fi.layer == 3 && mp3_valid_rate(fi.hz) &&
            (fi.channels == 1 || fi.channels == 2)) {
            if (!got_frame && !told && mp3_info_frame(m->in_buf + m->in_pos + fi.frame_offset, (size_t)(fi.frame_bytes - fi.frame_offset), &skip, &pad)) {
                told = true;
                m->in_pos += (size_t)fi.frame_bytes;
                continue;
            }
            if (!got_frame) {
                if (skipped_before_first + (uint64_t)fi.frame_offset > MP3_INIT_SCAN_LIMIT) {
                    return ERR_NOT_SOUND;
                }
                got_frame = true;
                first_frame_off = abs_frame_off;
                first_hz = (uint32_t)fi.hz;
                first_ch = (uint32_t)fi.channels;
            }
            if ((uint32_t)fi.hz == first_hz) {
                if (frame_idx % m->seek_stride == 0) {
                    (void)mp3_push_seekpoint(m, abs_frame_off, total_samples);
                }
                total_samples += (uint64_t)samples;
                int payload = fi.frame_bytes - fi.frame_offset;
                if (payload > 0) total_audio_bytes += (uint64_t)payload;
                frame_idx++;
            }
        } else if (!got_frame) {
            skipped_before_first += (uint64_t)fi.frame_bytes;
            if (skipped_before_first > MP3_INIT_SCAN_LIMIT) {
                return ERR_NOT_SOUND;
            }
        }
        m->in_pos += (size_t)fi.frame_bytes;
    }

    if (!got_frame || total_samples == 0) return ERR_NOT_SOUND;

    if ((uint64_t)skip + pad >= total_samples) skip = pad = 0;
    m->audio_offset = first_frame_off;
    m->skip = skip;
    m->total_samples = total_samples - pad;
    m->sample_rate = first_hz;
    m->channels = first_ch;
    m->native_pos = 0;

    if (fseeko(f->fp, (off_t)m->audio_offset, SEEK_SET) != 0) return ERR_DAMAGED;
    mp3_seek_stream(f, m->audio_offset);

    f->kind = KIND_MP3;
    f->rate = (double)first_hz;
    f->channels = first_ch;
    f->native_frames = m->total_samples - skip;
    plan_mix(f, 0);
    int32_t e = mp3_seek_native(f, skip);
    if (e != 0) return e;

    info->rate = f->rate;
    info->channels = f->channels;
    info->format = FMT_MP3;
    info->bits = 0;
    info->bit_rate = (total_samples > 0)
        ? (uint32_t)((double)total_audio_bytes * 8.0 * f->rate / (double)total_samples)
        : 0;
    return 0;
}

static int32_t mp3_decode_next_frame(struct sm_file *f) {
    struct mp3_state *m = &f->mp3;
    uint64_t next_sample = m->frame_valid ? (m->frame_start_sample + m->pcm_len) : m->native_pos;

    for (;;) {
        if (m->in_len - m->in_pos < 16384 && !m->in_eof) {
            if (!mp3_refill(f)) return ERR_DAMAGED;
        }
        size_t avail = m->in_len - m->in_pos;
        if (avail == 0) {
            m->frame_valid = false;
            return 0;
        }

        mp3dec_frame_info_t fi;
        memset(&fi, 0, sizeof fi);
        int samples = mp3dec_decode_frame(m->dec, m->in_buf + m->in_pos, (int)avail, m->pcm_buf, &fi);
        if (fi.frame_bytes <= 0) {
            if (m->in_eof) {
                m->frame_valid = false;
                return 0;
            }
            m->frame_valid = false;
            return ERR_DAMAGED;
        }
        if ((size_t)fi.frame_bytes > avail) {
            m->frame_valid = false;
            return 0;
        }
        m->in_pos += (size_t)fi.frame_bytes;

        if (samples > 0 && fi.layer == 3 && (uint32_t)fi.hz == m->sample_rate &&
            (fi.channels == 1 || fi.channels == 2)) {
            m->pcm_channels = (uint32_t)fi.channels;
            m->pcm_len = (uint32_t)samples;
            m->pcm_pos = 0;
            m->frame_start_sample = next_sample;
            m->frame_valid = true;
            return 1;
        }
        if (samples == 0 && fi.layer == 3 && (uint32_t)fi.hz == m->sample_rate &&
            (fi.channels == 1 || fi.channels == 2)) {
            // Bit reservoir fill frame (e.g., right after mid-stream seek): keep sample timeline aligned.
            next_sample += (fi.hz >= 32000) ? 1152u : 576u;
        }
    }
}

static void mp3_copy_samples(const struct mp3_state *m, uint32_t out_ch, float *dst, size_t take) {
    const float *src = m->pcm_buf + (size_t)m->pcm_pos * m->pcm_channels;
    if (m->pcm_channels == out_ch) {
        memcpy(dst, src, take * out_ch * sizeof(float));
    } else if (m->pcm_channels == 1 && out_ch == 2) {
        for (size_t i = 0; i < take; i++) {
            dst[2 * i] = src[i];
            dst[2 * i + 1] = src[i];
        }
    } else {
        for (size_t i = 0; i < take; i++) {
            dst[i] = 0.5f * (src[2 * i] + src[2 * i + 1]);
        }
    }
}

static int64_t mp3_read_native(struct sm_file *f, float *out, size_t want_frames) {
    struct mp3_state *m = &f->mp3;
    if (m->native_pos >= m->total_samples) return 0;
    uint64_t rem = m->total_samples - m->native_pos;
    size_t todo = want_frames < rem ? want_frames : (size_t)rem;
    size_t done = 0;
    while (done < todo) {
        if (!m->frame_valid || m->pcm_pos >= m->pcm_len) {
            int32_t r = mp3_decode_next_frame(f);
            if (r < 0) return done > 0 ? (int64_t)done : r;
            if (r == 0) break;
        }
        uint32_t avail = m->pcm_len - m->pcm_pos;
        size_t take = todo - done;
        if (take > avail) take = avail;
        mp3_copy_samples(m, f->channels, out + done * f->channels, take);
        m->pcm_pos += (uint32_t)take;
        m->native_pos += take;
        done += take;
    }
    return (int64_t)done;
}

static int32_t mp3_seek_native(struct sm_file *f, uint64_t target) {
    struct mp3_state *m = &f->mp3;
    if (target > m->total_samples) target = m->total_samples;

    if (m->frame_valid &&
        target >= m->frame_start_sample &&
        target < m->frame_start_sample + m->pcm_len) {
        m->pcm_pos = (uint32_t)(target - m->frame_start_sample);
        m->native_pos = target;
        return 0;
    }

    if (target == m->total_samples) {
        m->frame_valid = false;
        m->native_pos = target;
        return 0;
    }

    // If moving forward only slightly, decode forward without resetting state.
    if (m->frame_valid) {
        uint64_t cur_end = m->frame_start_sample + m->pcm_len;
        if (target >= cur_end && target - cur_end < 1152u * 32u) {
            while (m->frame_start_sample + m->pcm_len <= target) {
                int32_t r = mp3_decode_next_frame(f);
                if (r < 0) return r;
                if (r == 0) {
                    m->native_pos = target;
                    return 0;
                }
            }
            m->pcm_pos = (uint32_t)(target - m->frame_start_sample);
            m->native_pos = target;
            return 0;
        }
    }

    uint64_t start_off = m->audio_offset;
    uint64_t start_sample = 0;
    if (target > 0 && m->seek_count > 0) {
        size_t best = 0;
        for (size_t i = 0; i < m->seek_count; i++) {
            if (m->seektable[i].sample <= target) best = i;
            else break;
        }
        // Step back one checkpoint to warm up the MP3 bit reservoir and MDCT overlap.
        if (best > 0) best--;
        start_off = m->seektable[best].offset;
        start_sample = m->seektable[best].sample;
    }

    if (fseeko(f->fp, (off_t)start_off, SEEK_SET) != 0) return ERR_DAMAGED;
    mp3_seek_stream(f, start_off);
    m->native_pos = start_sample;

    for (;;) {
        int32_t r = mp3_decode_next_frame(f);
        if (r < 0) return r;
        if (r == 0) {
            m->native_pos = target;
            return 0;
        }
        uint64_t end = m->frame_start_sample + m->pcm_len;
        if (target >= m->frame_start_sample && target < end) {
            m->pcm_pos = (uint32_t)(target - m->frame_start_sample);
            m->native_pos = target;
            return 0;
        }
    }
}

// ---- Backend dispatch ----

static int64_t backend_read_native(struct sm_file *f, float *out, size_t want_frames) {
    if (f->kind == KIND_WAV) return wav_read_native(f, out, want_frames);
    if (f->kind == KIND_FLAC) return flac_read_native(f, out, want_frames);
    return mp3_read_native(f, out, want_frames);
}

static int32_t backend_seek_native(struct sm_file *f, uint64_t frame) {
    if (f->kind == KIND_WAV) return wav_seek_native(f, frame);
    if (f->kind == KIND_FLAC) return flac_seek_native(f, frame);
    return mp3_seek_native(f, f->mp3.skip + frame);
}

// ---- Deterministic Blackman-windowed sinc resampler ----

static bool ensure_res_window(struct sm_file *f, int64_t lo, int64_t hi) {
    // Clamp requested valid range inside [0, native_frames].
    int64_t want_lo = lo < 0 ? 0 : lo;
    int64_t want_hi = hi > (int64_t)f->native_frames ? (int64_t)f->native_frames : hi;
    if (want_hi <= want_lo) return true;

    if (f->res_buf_len > 0 && want_lo >= f->res_buf_start &&
        want_hi <= f->res_buf_start + (int64_t)f->res_buf_len) {
        return true;
    }

    int64_t cur_end = f->res_buf_start + (int64_t)f->res_buf_len;
    if (f->res_buf_len > 0 && want_lo >= f->res_buf_start && want_lo < cur_end &&
        want_hi > cur_end) {
        // Slide down and append.
        size_t drop = (size_t)(want_lo - f->res_buf_start);
        size_t keep = f->res_buf_len - drop;
        if (keep > 0) {
            memmove(f->res_buf, f->res_buf + drop * 2, keep * 2 * sizeof(float));
        }
        f->res_buf_start = want_lo;
        f->res_buf_len = keep;
        if ((int64_t)f->res_backend_pos != cur_end) {
            if (backend_seek_native(f, (uint64_t)cur_end) != 0) return false;
            f->res_backend_pos = (uint64_t)cur_end;
        }
    } else if (f->res_buf_len > 0 && want_lo == cur_end) {
        f->res_buf_start = want_lo;
        f->res_buf_len = 0;
        if ((int64_t)f->res_backend_pos != want_lo) {
            if (backend_seek_native(f, (uint64_t)want_lo) != 0) return false;
            f->res_backend_pos = (uint64_t)want_lo;
        }
    } else {
        // Fresh seek.
        if (backend_seek_native(f, (uint64_t)want_lo) != 0) return false;
        f->res_backend_pos = (uint64_t)want_lo;
        f->res_buf_start = want_lo;
        f->res_buf_len = 0;
    }

    while (f->res_buf_len < RES_BUF_CAP &&
           f->res_buf_start + (int64_t)f->res_buf_len < (int64_t)f->native_frames) {
        size_t room = RES_BUF_CAP - f->res_buf_len;
        if (room > BLOCK) room = BLOCK;
        int64_t got = backend_read_native(f, f->native_scratch, room);
        if (got < 0) return false;
        if (got == 0) break;
        mix_to_stereo(f, f->native_scratch, f->res_buf + f->res_buf_len * 2, (size_t)got);
        f->res_buf_len += (size_t)got;
        f->res_backend_pos += (uint64_t)got;
        if ((size_t)got < room) break;
    }
    return true;
}

static void res_sample_at(const struct sm_file *f, int64_t idx, float *l, float *r) {
    if (idx < 0 || idx >= (int64_t)f->native_frames) {
        *l = 0.0f;
        *r = 0.0f;
        return;
    }
    int64_t rel = idx - f->res_buf_start;
    if (rel < 0 || (size_t)rel >= f->res_buf_len) {
        *l = 0.0f;
        *r = 0.0f;
        return;
    }
    *l = f->res_buf[rel * 2];
    *r = f->res_buf[rel * 2 + 1];
}

// ---- Public API ----

static bool detect_id3_skip(FILE *fp, uint64_t file_size, uint64_t *out_off) {
    uint64_t pos = 0;
    bool found = false;
    for (int i = 0; i < 8; i++) {
        if (pos + 10 > file_size) break;
        uint8_t id3[10];
        if (fseeko(fp, (off_t)pos, SEEK_SET) != 0 || fread(id3, 1, 10, fp) != 10) break;
        if (memcmp(id3, "ID3", 3) != 0) break;
        if (id3[3] == 0xFF || id3[4] == 0xFF) return false;
        if ((id3[6] | id3[7] | id3[8] | id3[9]) & 0x80) return false;
        uint64_t sz = ((uint64_t)id3[6] << 21) | ((uint64_t)id3[7] << 14) |
                      ((uint64_t)id3[8] << 7) | (uint64_t)id3[9];
        uint64_t footer = (id3[5] & 0x10) ? 10 : 0;
        uint64_t next = pos + 10 + sz + footer;
        if (next <= pos || next + 4 > file_size) return false;
        pos = next;
        found = true;
    }
    if (!found) return false;
    *out_off = pos;
    return true;
}

int32_t sm_file_open(const uint8_t *path, size_t len, struct sm_file_info *info, struct sm_file **out) {
    *out = NULL;
    if (!path || !info) return ERR_NOT_SOUND;

    char *name = malloc(len + 1);
    if (!name) return ERR_DAMAGED;
    memcpy(name, path, len);
    name[len] = '\0';

    if (access(name, R_OK) != 0) {
        free(name);
        return SM_NO_ENTRY;
    }
    struct stat st;
    if (stat(name, &st) != 0) {
        free(name);
        return SM_NO_ENTRY;
    }
    if (!S_ISREG(st.st_mode)) {
        free(name);
        return ERR_NOT_SOUND;
    }
    uint64_t file_size = (uint64_t)st.st_size;
    FILE *fp = fopen(name, "rb");
    free(name);
    if (!fp) return SM_NO_ENTRY;

    if (file_size < 12) {
        fclose(fp);
        return ERR_NOT_SOUND;
    }

    uint8_t magic[12];
    if (fread(magic, 1, 12, fp) != 12) {
        fclose(fp);
        return ERR_NOT_SOUND;
    }

    struct sm_file *f = calloc(1, sizeof *f);
    if (!f) {
        fclose(fp);
        return ERR_DAMAGED;
    }
    f->fp = fp;
    memset(info, 0, sizeof *info);

    int32_t e = ERR_NOT_SOUND;
    if (memcmp(magic, "RIFF", 4) == 0 && memcmp(magic + 8, "WAVE", 4) == 0) {
        e = open_wav(f, file_size, info);
    } else if (memcmp(magic, "fLaC", 4) == 0) {
        e = open_flac(f, 0, file_size, info);
    } else if (memcmp(magic, "FORM", 4) == 0 || memcmp(magic + 4, "ftyp", 4) == 0 ||
               memcmp(magic, "OggS", 4) == 0) {
        e = ERR_NOT_SOUND;
    } else if (memcmp(magic, "ID3", 3) == 0) {
        uint64_t off = 0;
        if (detect_id3_skip(fp, file_size, &off)) {
            uint8_t m12[12];
            size_t got = 0;
            if (fseeko(fp, (off_t)off, SEEK_SET) == 0) {
                got = fread(m12, 1, 12, fp);
            }
            if (got >= 4 && memcmp(m12, "fLaC", 4) == 0) {
                e = open_flac(f, off, file_size, info);
            } else if (got >= 4 && (memcmp(m12, "FORM", 4) == 0 || memcmp(m12, "RIFF", 4) == 0 ||
                                    memcmp(m12, "OggS", 4) == 0)) {
                e = ERR_NOT_SOUND;
            } else if (got >= 8 && memcmp(m12 + 4, "ftyp", 4) == 0) {
                e = ERR_NOT_SOUND;
            } else if (got >= 4) {
                e = open_mp3(f, off, file_size, info);
            }
        }
    } else if (magic[0] == 0xFF && (magic[1] & 0xE0) == 0xE0 && (magic[1] & 0x06) == 0x02) {
        e = open_mp3(f, 0, file_size, info);
    }

    if (e != 0) {
        sm_file_close(f);
        return e;
    }

    int64_t whole = (int64_t)(f->rate + 0.5);
    if ((double)whole == f->rate) {
        int64_t d = gcd64(whole, (int64_t)RATE);
        f->our_step = (int64_t)RATE / d;
        f->native_step = whole / d;
    }

    if (f->rate == RATE) {
        f->length = f->native_frames;
    } else {
        f->length = (uint64_t)((double)f->native_frames * RATE / f->rate + 0.999999);
    }
    info->frames = f->length;

    f->native_scratch = malloc((size_t)BLOCK * f->channels * sizeof(float));
    if (!f->native_scratch) {
        sm_file_close(f);
        return ERR_DAMAGED;
    }
    if (f->rate != RATE) {
        f->res_buf = malloc((size_t)RES_BUF_CAP * 2 * sizeof(float));
        if (!f->res_buf) {
            sm_file_close(f);
            return ERR_DAMAGED;
        }
        f->res_buf_start = 0;
        f->res_buf_len = 0;
        f->res_backend_pos = 0;
    }

    *out = f;
    return 0;
}

void sm_file_close(struct sm_file *f) {
    if (!f) return;
    if (f->fp) fclose(f->fp);
    free(f->native_scratch);
    free(f->res_buf);
    free(f->wav.raw_buf);
    free(f->flac.seektable);
    for (int c = 0; c < 8; c++) free(f->flac.chan_buf[c]);
    free(f->flac.residual);
    free(f->flac.frame_out);
    free(f->mp3.dec);
    free(f->mp3.in_buf);
    free(f->mp3.seektable);
    free(f);
}

int64_t sm_file_read(struct sm_file *f, float *out, size_t samples) {
    if (!f || !out) return ERR_DAMAGED;
    size_t want = samples / 2;
    if (want == 0 || f->at >= f->length) return 0;
    if (want > f->length - f->at) want = (size_t)(f->length - f->at);

    if (f->rate == RATE) {
        size_t done = 0;
        while (done < want) {
            size_t chunk = want - done;
            if (chunk > BLOCK) chunk = BLOCK;
            int64_t got = backend_read_native(f, f->native_scratch, chunk);
            if (got < 0) return done ? (int64_t)done : got;
            if (got == 0) break;
            mix_to_stereo(f, f->native_scratch, out + done * 2, (size_t)got);
            done += (size_t)got;
            if ((size_t)got < chunk) break;
        }
        f->at += done;
        return (int64_t)done;
    }

    double cutoff = (f->rate > RATE) ? (RATE / f->rate) * 0.92 : 0.92;
    size_t done = 0;
    while (done < want) {
        uint64_t idx = f->at + done;
        int64_t center;
        double frac;
        if (f->our_step > 0) {
            __uint128_t num = (__uint128_t)idx * (__uint128_t)f->native_step;
            center = (int64_t)(num / (uint64_t)f->our_step);
            frac = (double)(num % (uint64_t)f->our_step) / (double)f->our_step;
        } else {
            double pos = (double)idx * f->rate / RATE;
            center = (int64_t)floor(pos);
            frac = pos - (double)center;
        }

        int64_t lo = center - (SINC_HALF - 1);
        int64_t hi = center + SINC_HALF + 1; // exclusive
        if (!ensure_res_window(f, lo, hi)) {
            return done ? (int64_t)done : ERR_DAMAGED;
        }

        double acc_l = 0.0, acc_r = 0.0, wsum = 0.0;
        for (int k = -(SINC_HALF - 1); k <= SINC_HALF; k++) {
            double x = (double)k - frac;
            double sinc = (fabs(x) < 1e-12) ? cutoff : (sin(M_PI * cutoff * x) / (M_PI * x));
            double u = (x + (double)SINC_HALF) / (double)(2 * SINC_HALF);
            double w = 0.0;
            if (u > 0.0 && u < 1.0) {
                w = 0.42 - 0.5 * cos(2.0 * M_PI * u) + 0.08 * cos(4.0 * M_PI * u);
            }
            double coef = sinc * w;
            float sl, sr;
            res_sample_at(f, center + k, &sl, &sr);
            acc_l += coef * (double)sl;
            acc_r += coef * (double)sr;
            wsum += coef;
        }
        if (wsum != 0.0) {
            out[done * 2] = (float)(acc_l / wsum);
            out[done * 2 + 1] = (float)(acc_r / wsum);
        } else {
            out[done * 2] = 0.0f;
            out[done * 2 + 1] = 0.0f;
        }
        done++;
    }
    f->at += done;
    return (int64_t)done;
}

int32_t sm_file_seek(struct sm_file *f, uint64_t to) {
    if (!f) return ERR_DAMAGED;
    uint64_t frame = to > f->length ? f->length : to;
    if (f->rate == RATE) {
        int32_t e = backend_seek_native(f, frame);
        if (e != 0) return e;
        f->at = frame;
        return 0;
    }

    // Invalidate sliding window; next read seeks straight to exact required start.
    f->res_buf_len = 0;
    f->res_buf_start = 0;
    f->at = frame;
    return 0;
}

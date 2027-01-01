// Sound files as stereo f32 at 44.1 kHz: plain WAV directly, other WAV, AAC and ALAC through Media Foundation,
// MP3 and FLAC through dr_libs,
// as Windows tells their length and finds a place in them only roughly.
//
// All of them decode at the file's own rate. The change of rate is ours: each of our frames is worked out from the
// frames around its place in the file, so that a seek finds the very same samples as reading up to there.
#include "../mac/sound_mac.h"
#include <windows.h>
#include <wchar.h>
#include <smmintrin.h>

// Clang sees absolute header paths here. Keep the assertion, line and
// header name in CRT diagnostics without embedding the build directory.
#ifndef NDEBUG
#include <assert.h>
#define SM_AUDIO_ASSERT(expr) \
    ((expr) ? (void)0 : _wassert(_CRT_WIDE(#expr), _CRT_WIDE(__FILE_NAME__), __LINE__))
#define DRFLAC_ASSERT SM_AUDIO_ASSERT
#define DRMP3_ASSERT SM_AUDIO_ASSERT
#endif

// AVX2 is part of the Windows build's CPU requirement. Let dr_flac use its
// SSE4.1 predictor too. Retain the order and precision of the original filters.
#pragma clang fp contract(off)
#pragma clang attribute push (__attribute__((target("avx2"))), apply_to = function)
#define DRFLAC_SUPPORT_SSE41
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
// Keep the FLAC reader out of stereo(). Optimise the entry points for
// size while leaving the inner decoding routines at the normal -O2.
#define DRFLAC_API static __attribute__((unused, minsize, noinline, aligned(32)))
#define DRFLAC_PRIVATE static
#include "dr/dr_flac.h"
#define DR_MP3_NO_STDIO
#define DR_MP3_IMPLEMENTATION
#define DRMP3_API static __attribute__((unused, minsize, aligned(32)))
#define DRMP3_PRIVATE static
#include "dr/dr_mp3.h"
#pragma clang attribute pop

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RATE 44100
#define MAX_RATE 1000000
#define MOST_CHANNELS 32
#define GROUP 8 // number of stereo output frames computed together
#define WIDTH 32     // zero crossings of the filter to each side
#define READ 1024    // most output frames filtered at once
#define KEEP 65536   // largest single block accepted from Media Foundation
#define RUN_UP 8192  // read again and thrown away after a jump, so that the decoder has settled
#define SETTLE 4096  // of these, what is never handed out: the first piece after a jump is not the file's sound yet

struct sm_file {
    CO_MTA_USAGE_COOKIE mta;
    IMFSourceReader *reader;
    HANDLE wave, disk;
    struct wave_cache *cache;
    int64_t wave_start;
    drflac *flac;
    drmp3 *mp3;
    drmp3_seek_point *places;
    uint32_t channels, bits;
    bool is_float;
    int64_t rate, native_frames, length, at;
    float mix[MOST_CHANNELS][2];
    // The file's frames `from` to `from + count`, already stereo; the next that is decoded comes behind them.
    float *kept;
    int64_t from, count, capacity, span;
    // Where Windows said the last piece belongs, and what to add to that. With AAC some Windows are 1024 frames early or late.
    int64_t said, shift;
    int64_t good; // what lies before is from a decoder that had not settled
    bool ended;
    // Only when the file has another rate than ours: `up` filters of `2 * half` numbers, one for each place between frames.
    int64_t up, down, half;
    float *filter;
};

static int64_t gcd(int64_t a, int64_t b) {
    while (b) { int64_t t = a % b; a = b; b = t; }
    return a;
}

// How loud each speaker of a surround file is on our left and right. Quieter, so that all at once can't pass full scale.
static void plan_mix(struct sm_file *f, uint32_t mask) {
    if (f->channels == 1) { f->mix[0][0] = f->mix[0][1] = 1; return; }
    if (!mask && f->channels == 6) mask = 0x3F;
    const float half = 0.70710678f;
    float total[2] = {0, 0};
    uint32_t c = 0;
    for (uint32_t bit = 1; bit && c < f->channels; bit <<= 1) {
        if (!(mask & bit)) continue;
        float l = 0, r = 0;
        switch (bit) {
        case 0x1: l = 1; break;
        case 0x2: r = 1; break;
        case 0x4: case 0x100: l = r = half; break;
        case 0x10: case 0x40: case 0x200: l = half; break;
        case 0x20: case 0x80: case 0x400: r = half; break;
        default: break; // the deep one, and those above
        }
        f->mix[c][0] = l; f->mix[c][1] = r;
        total[0] += l; total[1] += r;
        c++;
    }
    if (c < f->channels || total[0] == 0 || total[1] == 0) {
        // No layout: the first two are nearly always left and right.
        memset(f->mix, 0, sizeof f->mix);
        f->mix[0][0] = f->mix[1][1] = 1;
        return;
    }
    float most = total[0] > total[1] ? total[0] : total[1];
    for (c = 0; c < f->channels; c++) { f->mix[c][0] /= most; f->mix[c][1] /= most; }
}

static double bessel(double x) {
    double sum = 1, term = 1;
    for (int k = 1; k < 40; k++) {
        double a = x / (2 * k);
        term *= a * a;
        double next = sum + term;
        // x is in [0,10]. After k=5 each term can only get smaller.
        if (k >= 5 && next == sum) break;
        sum = next;
    }
    return sum;
}

static double filter_tap(double t, double half, double cut, double denominator) {
    const double pi = 3.14159265358979323846;
    double x = t / half;
    return fabs(x) >= 1 ? 0 : (t == 0 ? cut : sin(pi * cut * t) / (pi * t)) * bessel(10 * sqrt(1 - x * x)) / denominator;
}

static bool keep_span(struct sm_file *f) {
    // A whole input span, including the filter wings. Media Foundation
    // also needs two blocks while measuring its timestamp shift.
    f->span = (READ * f->rate + RATE - 1) / RATE + 2 * f->half + 1;
    f->capacity = f->reader ? f->span + 8192 : f->span;
    f->kept = malloc((size_t)f->capacity * 2 * sizeof(float));
    return f->kept != NULL;
}

static bool plan_filter(struct sm_file *f) {
    int64_t d = gcd(f->rate, RATE);
    f->up = RATE / d;
    f->down = f->rate / d;
    double narrow = f->down > f->up ? (double)f->up / (double)f->down : 1, cut = 0.95 * narrow;
    f->half = (int64_t)ceil(WIDTH / narrow);
    f->filter = malloc((size_t)((f->up + GROUP - 1) * f->half * 2) * sizeof(float));
    if (!f->filter) return false;
    // The same kernel serves every read. Calculate each tap just once before normalising.
    // No frames are decoded yet. The input span includes a stereo frame
    // per tap, enough space for the unnormalised doubles until the first read.
    static_assert(sizeof(double) == 2 * sizeof(float));
    if (!keep_span(f)) return false;
    double *taps = (void *)f->kept;
    const double denominator = bessel(10);
    // Store a row per tap in playback order. At any seek position, each vector
    // now reads adjacent coefficients, including across the end of the cycle.
    const int64_t stride = f->up + GROUP - 1;
    const int64_t n = 2 * f->half;
    for (int64_t i = 0; i <= f->up / 2; i++) {
        int64_t p = i * f->down % f->up;
        double a = (double)p / (double)f->up;
        double sum = 0;
        for (int64_t k = 0; k < n; k++) {
            taps[k] = filter_tap((double)(k - f->half + 1) - a, (double)f->half, cut, denominator);
            sum += taps[k];
        }
        for (int64_t k = 0; k < n; k++) f->filter[k * stride + i] = (float)(taps[k] / sum);

        // Opposite phases share an even kernel in reverse order. Only reuse
        // values at exactly mirrored distances. Sum in the original order.
        int64_t mirror = f->up - i;
        if (!i || mirror == i) continue;
        double b = (double)(f->up - p) / (double)f->up;
        sum = 0;
        for (int64_t k = 0; k < n; k++) {
            int64_t j = n - 1 - k;
            double t = (double)(k - f->half + 1) - b;
            if (t != -((double)(j - f->half + 1) - a)) taps[j] = filter_tap(t, (double)f->half, cut, denominator);
            sum += taps[j];
        }
        for (int64_t k = 0; k < n; k++) f->filter[k * stride + mirror] = (float)(taps[n - 1 - k] / sum);
    }
    for (int64_t k = 0; k < 2 * f->half; k++) {
        float *row = f->filter + k * stride;
        for (int i = 0; i < GROUP - 1; i++) row[i + f->up] = row[i];
    }
    return true;
}

static uint32_t letters(const GUID *g) {
    if (IsEqualGUID(g, &MFAudioFormat_MP3)) return 0x2E6D7033;
    if (IsEqualGUID(g, &MFAudioFormat_AAC) || IsEqualGUID(g, &MFAudioFormat_ADTS)) return 0x61616320;
    // The MP4 reader names ALAC by its four letters, others by its number.
    if (IsEqualGUID(g, &MFAudioFormat_ALAC) || g->Data1 == 0x63616C61 || g->Data1 == 0x616C6163) return 0x616C6163;
    if (IsEqualGUID(g, &MFAudioFormat_FLAC)) return 0x666C6163;
    if (IsEqualGUID(g, &MFAudioFormat_PCM) || IsEqualGUID(g, &MFAudioFormat_Float)) return 0x6C70636D;
    return 0;
}

#define SOUND ((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM)
static UINT32 number(IMFMediaType *t, const GUID *key) { UINT32 v = 0; return SUCCEEDED(IMFMediaType_GetUINT32(t, key, &v)) ? v : 0; }

// Asks for plain samples at the file's own rate: as they are when it has whole numbers, else as f32.
// Local MP3 and FLAC need neither Media Foundation nor its codecs.
static typeof(&MFCreateMediaType) create_media_type;
static typeof(&MFCreateSourceReaderFromURL) create_reader;

static HRESULT ask_for(struct sm_file *f, const GUID *kind, uint32_t bits) {
    IMFMediaType *t = NULL;
    HRESULT e = create_media_type(&t);
    if (SUCCEEDED(e)) e = IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
    if (SUCCEEDED(e)) e = IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, kind);
    if (SUCCEEDED(e) && bits) e = IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_BITS_PER_SAMPLE, bits);
    if (SUCCEEDED(e)) e = IMFSourceReader_SetCurrentMediaType(f->reader, SOUND, NULL, t);
    if (t) IMFMediaType_Release(t);
    return e;
}

static HRESULT set_up_windows(struct sm_file *f, struct sm_file_info *info, uint32_t *mask) {
    IMFMediaType *t = NULL;
    GUID kind;
    HRESULT e = IMFSourceReader_SetStreamSelection(f->reader, (DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if (SUCCEEDED(e)) e = IMFSourceReader_SetStreamSelection(f->reader, SOUND, TRUE);
    if (SUCCEEDED(e)) e = IMFSourceReader_GetNativeMediaType(f->reader, SOUND, 0, &t);
    if (SUCCEEDED(e)) e = IMFMediaType_GetGUID(t, &MF_MT_SUBTYPE, &kind);
    if (FAILED(e)) { if (t) IMFMediaType_Release(t); return e; }
    info->format = letters(&kind);
    info->bits = info->format == 0x2E6D7033 || info->format == 0x61616320 ? 0 : number(t, &MF_MT_AUDIO_BITS_PER_SAMPLE);
    info->bit_rate = number(t, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND) * 8;
    IMFMediaType_Release(t);
    t = NULL;
    // What is made of whole numbers comes as such, untouched by any converter of Windows'.
    e = info->bits && !IsEqualGUID(&kind, &MFAudioFormat_Float) ? ask_for(f, &MFAudioFormat_PCM, info->bits) : ask_for(f, &MFAudioFormat_Float, 0);
    if (FAILED(e)) e = ask_for(f, &MFAudioFormat_PCM, 0);
    if (SUCCEEDED(e)) e = IMFSourceReader_GetCurrentMediaType(f->reader, SOUND, &t);
    if (SUCCEEDED(e)) e = IMFMediaType_GetGUID(t, &MF_MT_SUBTYPE, &kind);
    if (FAILED(e)) { if (t) IMFMediaType_Release(t); return e; }
    f->is_float = IsEqualGUID(&kind, &MFAudioFormat_Float);
    f->bits = number(t, &MF_MT_AUDIO_BITS_PER_SAMPLE);
    f->channels = number(t, &MF_MT_AUDIO_NUM_CHANNELS);
    f->rate = number(t, &MF_MT_AUDIO_SAMPLES_PER_SECOND);
    *mask = number(t, &MF_MT_AUDIO_CHANNEL_MASK);
    IMFMediaType_Release(t);
    if (!f->channels || f->channels > MOST_CHANNELS || f->rate < 1000 || f->rate > MAX_RATE || (f->is_float ? f->bits != 32 : f->bits != 8 && f->bits != 16 && f->bits != 24 && f->bits != 32)) return MF_E_INVALIDMEDIATYPE;
    PROPVARIANT v;
    PropVariantInit(&v);
    e = IMFSourceReader_GetPresentationAttribute(f->reader, (DWORD)MF_SOURCE_READER_MEDIASOURCE, &MF_PD_DURATION, &v);
    if (FAILED(e)) return e;
    f->native_frames = (int64_t)((double)v.uhVal.QuadPart * (double)f->rate / 1e7 + 0.5);
    return S_OK;
}

static HRESULT set_up_dr(struct sm_file *f, struct sm_file_info *info) {
    f->is_float = f->mp3 != NULL;
    f->bits = 32;
    f->channels = f->mp3 ? f->mp3->channels : f->flac->channels;
    f->rate = f->mp3 ? f->mp3->sampleRate : f->flac->sampleRate;
    if (!f->channels || f->channels > MOST_CHANNELS || f->rate < 1000 || f->rate > MAX_RATE) return MF_E_INVALIDMEDIATYPE;
    info->format = f->mp3 ? 0x2E6D7033 : 0x666C6163;
    info->bits = f->mp3 ? 0 : f->flac->bitsPerSample;
    if (f->mp3) {
        f->native_frames = (int64_t)drmp3_get_pcm_frame_count(f->mp3);
    } else f->native_frames = (int64_t)f->flac->totalPCMFrameCount;
    return S_OK;
}

// A disk read may outlast the speaker's queue. The player never has to do it
// on its own thread while music is playing. Keep up to six half-second pieces,
// at most 576 KiB in total. A single thread-pool job fills the unoccupied slots.
#define WAVE_SLOTS 6
struct wave_cache {
    SRWLOCK lock;
    CONDITION_VARIABLE ready;
    PTP_WORK job;
    HANDLE file;
    DWORD remaining, piece, at;
    unsigned first, count;
    bool running, stop;
    uint8_t bytes[];
};

static void CALLBACK wave_prefetch(PTP_CALLBACK_INSTANCE, void *arg, PTP_WORK) {
    struct wave_cache *w = arg;
    AcquireSRWLockExclusive(&w->lock);
    while (!w->stop && w->remaining && w->count < WAVE_SLOTS) {
        unsigned slot = (w->first + w->count) % WAVE_SLOTS;
        DWORD bytes = w->remaining < w->piece ? w->remaining : w->piece, got;
        ReleaseSRWLockExclusive(&w->lock);
        bool ok = ReadFile(w->file, w->bytes + slot * w->piece, bytes, &got, NULL) && got == bytes;
        AcquireSRWLockExclusive(&w->lock);
        if (!ok) { w->remaining = 0; break; }
        w->remaining -= bytes;
        w->count++;
        WakeConditionVariable(&w->ready);
    }
    w->running = false;
    WakeConditionVariable(&w->ready);
    ReleaseSRWLockExclusive(&w->lock);
}

// Only the player calls this, before it moves or closes the handle.
static void wave_stop(struct wave_cache *w) {
    if (!w->job) return;
    AcquireSRWLockExclusive(&w->lock);
    w->stop = true;
    ReleaseSRWLockExclusive(&w->lock);
    WaitForThreadpoolWorkCallbacks(w->job, TRUE);
    w->running = w->stop = false;
}

static void wave_free(struct wave_cache *w) {
    wave_stop(w);
    if (w->job) CloseThreadpoolWork(w->job);
    free(w);
}

static HRESULT wave_cache(struct sm_file *f) {
    DWORD block = f->channels * (f->bits / 8);
    DWORD limit = 98304 / block;
    DWORD piece = (f->rate / 2 < limit ? (DWORD)f->rate / 2 : limit) * block;
    DWORD bytes = (DWORD)f->native_frames * block;
    DWORD room = bytes < WAVE_SLOTS * piece ? bytes : WAVE_SLOTS * piece;
    struct wave_cache *w = malloc(sizeof *w + room);
    if (!w) return E_OUTOFMEMORY;
    memset(w, 0, sizeof *w);
    InitializeSRWLock(&w->lock);
    InitializeConditionVariable(&w->ready);
    w->piece = piece;
    w->remaining = bytes;
    w->file = f->wave;
    if (bytes > piece) {
        w->job = CreateThreadpoolWork(wave_prefetch, w, NULL);
        if (!w->job) { free(w); return E_OUTOFMEMORY; }
    }
    f->cache = w;
    return S_OK;
}

static bool wave_next(struct wave_cache *w) {
    if (!w->job) {
        DWORD got;
        return ReadFile(w->file, w->bytes, w->remaining, &got, NULL) && got == w->remaining;
    }
    AcquireSRWLockExclusive(&w->lock);
    if (w->at == w->piece) {
        w->at = 0;
        w->first = (w->first + 1) % WAVE_SLOTS;
        w->count--;
    }
    if (!w->running && w->remaining) {
        w->running = true;
        SubmitThreadpoolWork(w->job);
    }
    while (!w->count && w->running) SleepConditionVariableSRW(&w->ready, &w->lock, INFINITE, 0);
    bool ok = w->count > 0;
    ReleaseSRWLockExclusive(&w->lock);
    return ok;
}

static HRESULT more(struct sm_file *f, bool jumped);

static HRESULT set_up(struct sm_file *f, struct sm_file_info *info) {
    uint32_t mask = 0;
    HRESULT e = f->wave ? wave_cache(f) : f->reader ? set_up_windows(f, info, &mask) : set_up_dr(f, info);
    if (FAILED(e)) return e;
    f->length = (f->native_frames * RATE + f->rate - 1) / f->rate;
    info->frames = (uint64_t)f->length;
    info->rate = (double)f->rate;
    info->channels = f->channels;
    if (f->reader || f->channels > 2) plan_mix(f, mask);
    if (!f->reader && f->rate == RATE) return S_OK;
    if (!(f->rate == RATE ? keep_span(f) : plan_filter(f))) return E_OUTOFMEMORY;
    // The second piece shows how far off Windows' places are. What can't be read is told by the first read.
    if (f->reader && SUCCEEDED(more(f, false)) && !f->ended) {
        int64_t there = f->from + f->count;
        if (SUCCEEDED(more(f, false)) && f->from + f->count > there) f->shift = there - f->said;
    }
    return S_OK;
}

static bool media_there(void) {
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    static HRESULT e = E_FAIL;
    BOOL first;
    if (!InitOnceBeginInitialize(&once, 0, &first, NULL)) return false;
    if (first) {
        HMODULE platform = LoadLibraryExW(L"mfplat.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        HMODULE reader = LoadLibraryExW(L"mfreadwrite.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (platform && reader) {
            typeof(&MFStartup) start = (typeof(&MFStartup))(void *)GetProcAddress(platform, "MFStartup");
            create_media_type = (typeof(create_media_type))(void *)GetProcAddress(platform, "MFCreateMediaType");
            create_reader = (typeof(create_reader))(void *)GetProcAddress(reader, "MFCreateSourceReaderFromURL");
            if (start && create_media_type && create_reader) e = start(MF_VERSION, MFSTARTUP_LITE);
        }
        InitOnceComplete(&once, 0, NULL);
    }
    return SUCCEEDED(e);
}

// Keep the original handle for plain mono/stereo WAV. Anything that needs a
// decoder, a channel map or a different container stays with Media Foundation.
static bool direct_wave(struct sm_file *f, HANDLE h, const uint8_t *head, struct sm_file_info *info) {
    uint32_t size;
    memcpy(&size, head + 4, sizeof size);
    int64_t end = 8 + (int64_t)size, at = 12;
    LARGE_INTEGER length;
    if (memcmp(head + 8, "WAVE", 4) || !GetFileSizeEx(h, &length) || end > length.QuadPart) return false;
    WAVEFORMATEXTENSIBLE desc = {0};
    WAVEFORMATEX *fmt = &desc.Format;
    for (int i = 0; i < 64 && at + 8 <= end; i++) {
        struct { char tag[4]; uint32_t bytes; } chunk;
        DWORD got;
        if (!ReadFile(h, &chunk, 8, &got, NULL) || got != 8) return false;
        at += 8;
        if (chunk.bytes > end - at) return false;
        if (!memcmp(chunk.tag, "fmt ", 4)) {
            if (fmt->wFormatTag || (chunk.bytes != 16 && chunk.bytes != 18 && chunk.bytes != sizeof desc)) return false;
            if (!ReadFile(h, &desc, chunk.bytes, &got, NULL) || got != chunk.bytes) return false;
            if (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
                if (chunk.bytes != sizeof desc || fmt->cbSize != 22 || desc.Samples.wValidBitsPerSample != fmt->wBitsPerSample) return false;
                if (desc.dwChannelMask && desc.dwChannelMask != (fmt->nChannels == 1 ? 4 : 3)) return false;
                if (IsEqualGUID(&desc.SubFormat, &MFAudioFormat_PCM)) fmt->wFormatTag = WAVE_FORMAT_PCM;
                else if (IsEqualGUID(&desc.SubFormat, &MFAudioFormat_Float)) fmt->wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
                else return false;
            }
            uint32_t bits = fmt->wBitsPerSample;
            if (fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ? bits != 32 :
                fmt->wFormatTag != WAVE_FORMAT_PCM || (bits != 8 && bits != 16 && bits != 24 && bits != 32)) return false;
            if ((fmt->nChannels != 1 && fmt->nChannels != 2) || fmt->nBlockAlign != fmt->nChannels * bits / 8 ||
                fmt->nSamplesPerSec < 1000 || fmt->nSamplesPerSec > MAX_RATE ||
                fmt->nAvgBytesPerSec != fmt->nSamplesPerSec * fmt->nBlockAlign) return false;
            at += chunk.bytes;
        } else if (!memcmp(chunk.tag, "data", 4)) {
            if (!fmt->nBlockAlign || !chunk.bytes || chunk.bytes % fmt->nBlockAlign) return false;
            f->wave = h;
            f->wave_start = at;
            f->native_frames = chunk.bytes / fmt->nBlockAlign;
            f->channels = fmt->nChannels;
            f->rate = fmt->nSamplesPerSec;
            f->bits = info->bits = fmt->wBitsPerSample;
            f->is_float = fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
            info->format = 0x6C70636D;
            info->bit_rate = fmt->nAvgBytesPerSec * 8;
            return true;
        } else {
            // RIFF pads each chunk to an even byte boundary.
            at += (int64_t)chunk.bytes + (chunk.bytes & 1);
            if (!SetFilePointerEx(h, (LARGE_INTEGER){.QuadPart = at}, NULL, FILE_BEGIN)) return false;
        }
    }
    return false;
}

// Reuse the handle that supplied the signature. Reopening it via stdio for
// each decoder is costly, and the path might now refer to another file.
static size_t disk_read(void *file, void *out, size_t size) {
    DWORD n;
    if (size > MAXDWORD || !ReadFile(file, out, (DWORD)size, &n, NULL)) return 0;
    return n;
}

static drflac_bool32 flac_seek(void *file, int offset, drflac_seek_origin origin) {
    DWORD from = origin == DRFLAC_SEEK_SET ? FILE_BEGIN : origin == DRFLAC_SEEK_CUR ? FILE_CURRENT : FILE_END;
    return SetFilePointerEx(file, (LARGE_INTEGER){.QuadPart = offset}, NULL, from);
}

static drmp3_bool32 mp3_seek(void *file, int offset, drmp3_seek_origin origin) {
    DWORD from = origin == DRMP3_SEEK_SET ? FILE_BEGIN : origin == DRMP3_SEEK_CUR ? FILE_CURRENT : FILE_END;
    return SetFilePointerEx(file, (LARGE_INTEGER){.QuadPart = offset}, NULL, from);
}

static uint32_t disk_tell(void *file, int64_t *pos) {
    LARGE_INTEGER at;
    if (!SetFilePointerEx(file, (LARGE_INTEGER){0}, &at, FILE_CURRENT)) return 0;
    *pos = at.QuadPart;
    return 1;
}

static HRESULT open_dr(struct sm_file *f, HANDLE h) {
    f->disk = h;
    if (!flac_seek(h, 0, DRFLAC_SEEK_SET)) return MF_E_INVALID_POSITION;
    f->flac = drflac_open(disk_read, flac_seek, disk_tell, h, NULL);
    if (f->flac) return S_OK;
    if (!mp3_seek(h, 0, DRMP3_SEEK_SET)) return MF_E_INVALID_POSITION;
    drmp3 *mp3 = malloc(sizeof *mp3);
    if (!mp3) return E_OUTOFMEMORY;
    if (!drmp3_init(mp3, disk_read, mp3_seek, disk_tell, NULL, h, NULL)) {
        free(mp3);
        return MF_E_INVALIDMEDIATYPE;
    }
    f->mp3 = mp3;
    return S_OK;
}

int32_t sm_file_open(const uint8_t *path, size_t len, struct sm_file_info *info, struct sm_file **out) {
    *out = NULL;
    int k = len ? MultiByteToWideChar(CP_UTF8, 0, (const char *)path, (int)len, NULL, 0) : 0;
    wchar_t *name = calloc((size_t)k + 1, sizeof *name);
    if (!name) return E_OUTOFMEMORY;
    MultiByteToWideChar(CP_UTF8, 0, (const char *)path, (int)len, name, k);
    // What the file is stands in its first bytes. An MP3 may begin with anything.
    uint8_t head[12] = {0};
    HANDLE h = CreateFileW(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD a = GetFileAttributesW(name);
        free(name);
        return a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY) ? SM_NO_ENTRY : MF_E_INVALIDMEDIATYPE;
    }
    struct sm_file *f = calloc(1, sizeof *f);
    if (!f) { CloseHandle(h); free(name); return E_OUTOFMEMORY; }
    if (disk_read(h, head, sizeof head) != sizeof head) {
        CloseHandle(h);
        free(name);
        free(f);
        return MF_E_INVALIDMEDIATYPE;
    }
    HRESULT e = S_OK;
    bool riff = !memcmp(head, "RIFF", 4);
    bool wave = riff && direct_wave(f, h, head, info);
    if (!wave && (riff || !memcmp(head + 4, "ftyp", 4))) {
        CloseHandle(h);
        // The reader keeps the MTA alive for exactly its own lifetime. Its last
        // reference may be released by a different thread from the one opening it.
        e = CoIncrementMTAUsage(&f->mta);
        if (SUCCEEDED(e)) e = media_there() ? create_reader(name, NULL, &f->reader) : E_FAIL;
    } else if (!wave) e = open_dr(f, h);
    free(name);
    if (SUCCEEDED(e)) e = set_up(f, info);
    if (FAILED(e)) { sm_file_close(f); return e; }
    *out = f;
    return 0;
}

void sm_file_close(struct sm_file *f) {
    if (!f) return;
    if (f->reader) IMFSourceReader_Release(f->reader);
    if (f->cache) wave_free(f->cache);
    if (f->wave) CloseHandle(f->wave);
    if (f->mta) CoDecrementMTAUsage(f->mta);
    if (f->flac) drflac_close(f->flac);
    if (f->mp3) { drmp3_uninit(f->mp3); free(f->mp3); }
    free(f->places);
    free(f->kept);
    if (f->disk) CloseHandle(f->disk);
    free(f->filter);
    free(f);
}

static float sample(const struct sm_file *f, const uint8_t *p) {
    if (f->is_float) { float v; memcpy(&v, p, 4); return v; }
    if (f->bits == 16) return (float)(int16_t)(p[0] | p[1] << 8) / 32768.0f;
    if (f->bits == 24) return (float)((int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >> 8) / 8388608.0f;
    if (f->bits == 32) { int32_t v; memcpy(&v, p, 4); return (float)((double)v / 2147483648.0); }
    return ((float)p[0] - 128) / 128.0f;
}

static HRESULT room_for(struct sm_file *f, int64_t n) {
    if (n > KEEP) return MF_E_BUFFERTOOSMALL;
    // Leave the whole interval have() can ask for, even across several fills.
    if (f->count + n > f->capacity) {
        if (f->count > f->span) {
            int64_t gone = f->count - f->span;
            memmove(f->kept, f->kept + 2 * gone, (size_t)f->span * 2 * sizeof(float));
            f->from += gone;
            f->count = f->span;
        }
        // Some Windows decoders return larger blocks than dr_libs.
        if (n > f->capacity - f->count) {
            float *larger = realloc(f->kept, (size_t)(n + f->span) * 2 * sizeof(float));
            if (!larger) return E_OUTOFMEMORY;
            f->kept = larger;
            f->capacity = n + f->span;
        }
    }
    return S_OK;
}

// Expand backwards so no unread sample gets overwritten.
static void expand_mono(float *out, int64_t n) {
    while (n-- > 0) {
        float v = out[n];
        out[2 * n] = out[2 * n + 1] = v;
    }
}

// Both native WAV and Media Foundation supply packed mono or stereo PCM.
__attribute__((target("avx2")))
static void pcm(const struct sm_file *f, const uint8_t *raw, float *o, int64_t n) {
    uint32_t step = f->bits / 8;
    int64_t samples = n * f->channels;
    if (f->is_float) memcpy(o, raw, (size_t)samples * 4);
    else if (step == 2) {
        for (int64_t k = 0; k < samples; k++) {
            int16_t v;
            memcpy(&v, raw + 2 * k, 2);
            o[k] = (float)v * 0x1p-15f;
        }
    } else if (step == 3) {
        // Left-align four signed 24-bit samples. The last group can end
        // exactly at the end of the allocation, so read only twelve bytes.
        const __m128i order = _mm_setr_epi8(-1, 0, 1, 2, -1, 3, 4, 5, -1, 6, 7, 8, -1, 9, 10, 11);
        int64_t k = 0;
        for (; k + 4 <= samples; k += 4) {
            __m128i packed = _mm_setzero_si128();
            memcpy(&packed, raw + 3 * k, 12);
            __m128 v = _mm_cvtepi32_ps(_mm_shuffle_epi8(packed, order));
            _mm_storeu_ps(o + k, _mm_mul_ps(v, _mm_set1_ps(0x1p-31f)));
        }
        for (; k < samples; k++) o[k] = sample(f, raw + k * 3);
    } else if (step == 4) {
        for (int64_t k = 0; k < samples; k++) {
            int32_t v;
            memcpy(&v, raw + 4 * k, 4);
            o[k] = (float)v * 0x1p-31f;
        }
    } else {
        for (int64_t k = 0; k < samples; k++) o[k] = ((float)raw[k] - 128) * 0x1p-7f;
    }
    if (f->channels == 1) expand_mono(o, n);
}

// Puts `len` bytes of samples behind what is kept.
static HRESULT keep(struct sm_file *f, const uint8_t *p, size_t len) {
    uint32_t step = f->bits / 8, frame = step * f->channels;
    int64_t n = (int64_t)(len / frame);
    HRESULT e = room_for(f, n);
    if (FAILED(e)) return e;
    if (f->channels <= 2) {
        pcm(f, p, f->kept + 2 * f->count, n);
        f->count += n;
        return S_OK;
    }
    for (float *o = f->kept + 2 * f->count, *end = o + 2 * n; o < end; o += 2, p += frame) {
        o[0] = o[1] = 0;
        for (uint32_t c = 0; c < f->channels; c++) {
            float v = sample(f, p + c * step);
            o[0] += v * f->mix[c][0];
            o[1] += v * f->mix[c][1];
        }
    }
    f->count += n;
    return S_OK;
}

static int64_t stereo(struct sm_file *f, float *out, int64_t want);

// Decodes the next piece. After a jump Windows says itself where it belongs.
static HRESULT more(struct sm_file *f, bool jumped) {
    DWORD flags = 0;
    LONGLONG when = 0;
    IMFSample *s = NULL;
    HRESULT e = IMFSourceReader_ReadSample(f->reader, SOUND, 0, NULL, &flags, &when, &s);
    if (SUCCEEDED(e) && (flags & MF_SOURCE_READERF_ERROR)) e = MF_E_INVALID_STREAM_DATA;
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) f->ended = true;
    if (FAILED(e) || !s) { if (s) IMFSample_Release(s); return e; }
    IMFMediaBuffer *b = NULL;
    BYTE *p = NULL;
    DWORD len = 0;
    e = IMFSample_ConvertToContiguousBuffer(s, &b);
    if (SUCCEEDED(e)) e = IMFMediaBuffer_Lock(b, &p, NULL, &len);
    if (SUCCEEDED(e)) {
        f->said = (int64_t)((double)when * (double)f->rate / 1e7 + 0.5);
        if (jumped) { f->from = f->said + f->shift; f->count = 0; }
        e = keep(f, p, len);
        IMFMediaBuffer_Unlock(b);
    }
    if (b) IMFMediaBuffer_Release(b);
    IMFSample_Release(s);
    return e;
}

// Extend the MP3 index only on a jump, up to the requested frame. Use the
// vendored dr_mp3 header scanner, including its 16-frame synthesis lead-in.
// The normal decoder still performs the seek (including gapless delay).
static void index_to(struct sm_file *f, uint64_t to) {
    drmp3 *d = f->mp3;
    uint64_t target = to + d->delayInPCMFrames;
    uint64_t length = (uint64_t)f->native_frames + d->delayInPCMFrames;
    unsigned count = d->seekPointCount;
    uint64_t pos = count ? f->places[count - 1].pcmFrameIndex : 0;
    // At most 256 entries. Round each mark down to the nearest whole frame.
    uint64_t gap = length / 256 + 1;
    if (gap < d->sampleRate) gap = d->sampleRate;
    uint64_t step = gap + DRMP3_MAX_PCM_FRAMES_PER_MP3_FRAME;
    if (target > length || target < pos + step) return;
    uint64_t capacity = length / gap;
    if (!f->places) {
        f->places = malloc(capacity * sizeof *f->places);
        if (!f->places) return;
    }
    // Resuming through dr_mp3 restores the bit reservoir before the scanner runs.
    if (!drmp3_seek_to_pcm_frame(d, count ? pos - d->delayInPCMFrames : 0)
        || d->currentPCMFrame != pos || d->pcmFramesRemainingInMP3Frame) return;
    // Align the last new entry with this jump to avoid decoding a whole gap.
    uint64_t next = pos + step + (target - pos) % step;
    uint64_t offsets[DRMP3_SEEK_LEADING_MP3_FRAMES];
    uint64_t k = 0;
    while (next <= target && count < capacity && d->streamCursor >= d->dataSize) {
        uint64_t byte = d->streamCursor - d->dataSize;
        uint32_t frames = drmp3_decode_next_frame_ex(d, NULL, NULL, NULL);
        // Leave unusual or damaged streams to the decoder from the last good point.
        if (!frames || d->mp3FramesSkipped || d->mp3FrameSampleRate != d->sampleRate) break;
        if (pos + frames > next && k >= DRMP3_SEEK_LEADING_MP3_FRAMES) {
            f->places[count++] = (drmp3_seek_point){
                .seekPosInBytes = offsets[k % DRMP3_SEEK_LEADING_MP3_FRAMES],
                .pcmFrameIndex = pos, .mp3FramesToDiscard = DRMP3_SEEK_LEADING_MP3_FRAMES,
            };
            next += step;
        }
        offsets[k++ % DRMP3_SEEK_LEADING_MP3_FRAMES] = byte;
        pos += frames;
    }
    if (count) drmp3_bind_seek_table(d, count, f->places);
    else drmp3_seek_to_pcm_frame(d, 0);
}

static HRESULT jump(struct sm_file *f, int64_t to) {
    if (!f->reader) {
        f->ended = false;
        f->count = 0;
        f->from = f->good = to;
        if (f->wave) {
            struct wave_cache *w = f->cache;
            wave_stop(w);
            w->first = w->count = w->at = 0;
            DWORD block = f->channels * (f->bits / 8);
            w->remaining = (DWORD)(f->native_frames - to) * block;
            LARGE_INTEGER where = {.QuadPart = f->wave_start + to * block};
            return SetFilePointerEx(f->wave, where, NULL, FILE_BEGIN) ? S_OK : MF_E_INVALID_POSITION;
        }
        if (f->mp3 && to) index_to(f, (uint64_t)to);
        return (f->mp3 ? drmp3_seek_to_pcm_frame(f->mp3, (drmp3_uint64)to) : drflac_seek_to_pcm_frame(f->flac, (drflac_uint64)to)) ? S_OK : MF_E_INVALID_POSITION;
    }
    // Sent elsewhere between a file's last piece and the word that it was the last, Windows waits for ever: so hear it out first.
    while (!f->ended && f->from + f->count + RUN_UP > f->native_frames && SUCCEEDED(more(f, false))) {}
    for (int64_t back = RUN_UP;; back *= 8) {
        int64_t from = to > back ? to - back : 0;
        PROPVARIANT v;
        PropVariantInit(&v);
        v.vt = VT_I8;
        v.hVal.QuadPart = (LONGLONG)((double)from * 1e7 / (double)f->rate);
        HRESULT e = IMFSourceReader_SetCurrentPosition(f->reader, &GUID_NULL, &v);
        f->ended = false;
        f->count = 0;
        f->from = from;
        // The start is the start, whatever Windows says.
        while (SUCCEEDED(e) && !f->count && !f->ended) e = more(f, from > 0);
        f->good = from > 0 ? f->from + SETTLE : 0;
        // It may land behind the place it was sent to: then from further back.
        if (FAILED(e) || f->good <= to || from == 0) return e;
    }
}

// Sees to it that the file's frames `a` to `b` are at hand, as far as there are any.
static HRESULT have(struct sm_file *f, int64_t a, int64_t b) {
    if (a < 0) a = 0;
    if (b > f->native_frames) b = f->native_frames;
    HRESULT e = S_OK;
    if (a < b && (a < f->from || a < f->good || a > f->from + f->count + RUN_UP * 4)) e = jump(f, a);
    // The file decoders accept a frame count. Keep just the overlap
    // needed for the next filter window and fill the rest in one call.
    if (!f->reader) {
        while (SUCCEEDED(e) && !f->ended && f->from + f->count < b) {
            if (b > f->from + f->capacity) {
                int64_t gone = a - f->from < f->count ? a - f->from : f->count;
                f->from += gone;
                f->count -= gone;
                if (f->count) memmove(f->kept, f->kept + 2 * gone, (size_t)f->count * 2 * sizeof(float));
            }
            int64_t n = stereo(f, f->kept + 2 * f->count, f->capacity - f->count);
            if (n < 0) return E_FAIL;
            if (!n) f->ended = true;
            f->count += n;
        }
        return e;
    }
    while (SUCCEEDED(e) && !f->ended && f->from + f->count < b) e = more(f, false);
    return e;
}

// Decode only whole frames inside the data chunk. A short file is a read
// error, never uninitialized audio. The current slot stays owned by the reader.
__attribute__((target("avx2")))
static int64_t read_wave(struct sm_file *f, float *out, int64_t want) {
    struct wave_cache *w = f->cache;
    int64_t left = f->native_frames - (f->from + f->count);
    if (want > left) want = left;
    uint32_t step = f->bits / 8, frame = f->channels * step;
    for (int64_t done = 0; done < want;) {
        if ((!w->at || w->at == w->piece) && !wave_next(w)) return -(int64_t)(E_FAIL & 0x7FFFFFFF);
        DWORD available = (w->piece - w->at) / frame;
        int64_t n = want - done < available ? want - done : available;
        const uint8_t *raw = w->bytes + w->first * w->piece + w->at;
        float *o = out + 2 * done;
        pcm(f, raw, o, n);
        w->at += (DWORD)n * frame;
        done += n;
    }
    return want;
}

// Use the same signed decoder as the resampler. This avoids linking a whole second
// FLAC decoding path for float output. Each conversion is an exact power-of-two scale.
__attribute__((target("avx2")))
static int64_t stereo(struct sm_file *f, float *out, int64_t want) {
    if (f->wave) return read_wave(f, out, want);
    if (f->mp3) {
        // dr_mp3 produces signed 16-bit samples. Convert and expand mono
        // straight into the final stereo buffer, in the player's block size.
        drmp3_int16 pcm[1536];
        int64_t done = 0;
        const int64_t capacity = 1536 / f->channels;
        while (done < want) {
            int64_t ask = want - done < capacity ? want - done : capacity;
            int64_t n = (int64_t)drmp3_read_pcm_frames_s16(f->mp3, ask, pcm);
            float *o = out + 2 * done;
            if (f->channels == 1) {
                for (int64_t k = 0; k < n; k++) o[2 * k] = o[2 * k + 1] = (float)pcm[k] * 0x1p-15f;
            } else {
                for (int64_t k = 0; k < 2 * n; k++) o[k] = (float)pcm[k] * 0x1p-15f;
            }
            done += n;
            if (n < ask) break;
        }
        return done;
    }
    drflac_int32 pcm[768];
    int64_t done = 0;
    const uint32_t channels = f->channels;
    const int64_t capacity = 768 / channels;
    while (done < want) {
        int64_t ask = want - done < capacity ? want - done : capacity;
        int64_t n = (int64_t)drflac_read_pcm_frames_s32(f->flac, ask, pcm);
        float *o = out + 2 * done;
        if (channels == 2) {
            for (int64_t k = 0; k < 2 * n; k++) o[k] = (float)pcm[k] * 0x1p-31f;
        } else if (channels == 1) {
            for (int64_t k = 0; k < n; k++) o[2 * k] = o[2 * k + 1] = (float)pcm[k] * 0x1p-31f;
        } else if (channels == 6) {
            // FLAC 5.1 order is L, R, centre, LFE, rear L, rear R.
            const float front = f->mix[0][0], side = f->mix[2][0];
            for (int64_t k = 0; k < n; k++) {
                const drflac_int32 *v = pcm + k * 6;
                float centre = ((float)v[2] * 0x1p-31f) * side;
                o[2 * k] = ((float)v[0] * 0x1p-31f) * front + centre + ((float)v[4] * 0x1p-31f) * side;
                o[2 * k + 1] = ((float)v[1] * 0x1p-31f) * front + centre + ((float)v[5] * 0x1p-31f) * side;
            }
        } else {
            // Other FLAC layouts have no channel mask here. As in plan_mix,
            // pass the first two channels through.
            for (int64_t k = 0; k < n; k++) {
                o[2 * k] = (float)pcm[k * channels] * 0x1p-31f;
                o[2 * k + 1] = (float)pcm[k * channels + 1] * 0x1p-31f;
            }
        }
        done += n;
        if (n < ask) break;
    }
    return done;
}

static_assert(GROUP == 8, "The filter uses two groups of four stereo frames.");
typedef float Audio __attribute__((ext_vector_type(8)));

// For the near-equal rates below, at most one input frame is skipped per group.
// A half-group of four adjacent stereo pairs needs only one load per tap.
// Specialise the loop for a gap in the first half, second half or neither.
__attribute__((target("avx2"), always_inline))
static inline void filter_group(Audio *sum, const float *first, const float *second, const float *h,
                                int64_t stride, int64_t taps, int gap, int64_t until, int64_t rem) {
    typedef int Mask __attribute__((ext_vector_type(8)));
    Mask shift = {};
    if (gap >= 0) {
        #pragma clang loop unroll(full)
        for (int a = 1; a < 4; a++) {
            int extra = (gap + a) * rem >= until;
            shift[2 * a] = shift[2 * a + 1] = -extra;
        }
    }
    #pragma clang loop unroll_count(2)
    for (int64_t j = 0; j < taps; j++) {
        Audio x;
        memcpy(&x, h + j * stride, sizeof x);
        #pragma clang loop unroll(full)
        for (int a = 0; a < GROUP; a += 4) {
            Audio v;
            const float *base = a ? second : first;
            memcpy(&v, base + j * 2, sizeof v);
            if (a == gap) {
                Audio extra;
                memcpy(&extra, base + (j + 1) * 2, sizeof extra);
                v = shift ? extra : v;
            }
            sum[a / 4] += v * (a ? __builtin_shufflevector(x, x, 4, 4, 5, 5, 6, 6, 7, 7)
                                  : __builtin_shufflevector(x, x, 0, 0, 1, 1, 2, 2, 3, 3));
        }
    }
}

// Two consecutive taps always fit: the kernel has twice as many taps
// as zero crossings on one side. Transpose pairs of stereo samples as
// opaque 64-bit units, then multiply and add in the original tap order.
__attribute__((target("avx2")))
static void filter_pairs(Audio *sum, const float **frame, const float *h, int64_t stride, int64_t taps) {
    typedef uint64_t Pair __attribute__((ext_vector_type(2)));
    #pragma clang loop unroll_count(2)
    for (int64_t j = 0; j < taps; j += 2) {
        Audio x, y;
        memcpy(&x, h + j * stride, sizeof x);
        memcpy(&y, h + (j + 1) * stride, sizeof y);
        #pragma clang loop unroll(full)
        for (int a = 0; a < GROUP; a += 4) {
            Pair p, q, r, s;
            memcpy(&p, frame[a] + j * 2, sizeof p);
            memcpy(&q, frame[a + 1] + j * 2, sizeof q);
            memcpy(&r, frame[a + 2] + j * 2, sizeof r);
            memcpy(&s, frame[a + 3] + j * 2, sizeof s);
            Pair ab = __builtin_shufflevector(p, q, 0, 2), cd = __builtin_shufflevector(r, s, 0, 2);
            Pair ef = __builtin_shufflevector(p, q, 1, 3), gh = __builtin_shufflevector(r, s, 1, 3);
            Audio first = (Audio)__builtin_shufflevector(ab, cd, 0, 1, 2, 3);
            Audio next = (Audio)__builtin_shufflevector(ef, gh, 0, 1, 2, 3);
            sum[a / 4] += first * (a ? __builtin_shufflevector(x, x, 4, 4, 5, 5, 6, 6, 7, 7)
                                     : __builtin_shufflevector(x, x, 0, 0, 1, 1, 2, 2, 3, 3));
            sum[a / 4] += next * (a ? __builtin_shufflevector(y, y, 4, 4, 5, 5, 6, 6, 7, 7)
                                    : __builtin_shufflevector(y, y, 0, 0, 1, 1, 2, 2, 3, 3));
        }
    }
}

__attribute__((target("avx2")))
int64_t sm_file_read(struct sm_file *f, float *out, size_t samples) {
    int64_t want = (int64_t)(samples / 2), done = 0;
    if (want > f->length - f->at) want = f->length - f->at;
    if (want > 0 && !f->kept) {
        // Here `from` is the decoder's position. No history is needed for a filter.
        if (f->from != f->at) {
            HRESULT e = jump(f, f->at);
            if (FAILED(e)) return -(int64_t)(e & 0x7FFFFFFF);
        }
        int64_t n = stereo(f, out, want);
        if (n < 0) return n;
        if (n < want) memset(out + 2 * n, 0, (size_t)(want - n) * 2 * sizeof(float));
        f->at += want;
        f->from = f->at;
        return want;
    }
    while (done < want) {
        int64_t n = want - done < READ ? want - done : READ, at = f->at;
        HRESULT e;
        if (!f->filter) {
            e = have(f, at, at + n);
            if (SUCCEEDED(e)) {
                // Copy the intersection. A short file or an inexact seek may
                // leave silence at either end, never read beyond the decoder.
                int64_t first = at > f->from ? at : f->from;
                int64_t end = at + n < f->from + f->count ? at + n : f->from + f->count;
                if (first != at || end != at + n) memset(out + 2 * done, 0, (size_t)n * 2 * sizeof(float));
                if (first < end) memcpy(out + 2 * (done + first - at), f->kept + 2 * (first - f->from), (size_t)(end - first) * 2 * sizeof(float));
            }
        } else {
            // The requested interval includes both filter wings. When it
            // arrived in full, even its last group fits. At EOF keep a
            // conservative bound for the groups before the short edge.
            const int64_t low = at * f->down / f->up, high = (at + n) * f->down / f->up + f->half + 1;
            e = have(f, low - f->half, high);
            // Advance by a whole number of input frames and a fractional phase.
            int64_t k = low - f->half + 1 - f->from, phase = at * f->down % f->up;
            int64_t step = f->down / f->up, rem = f->down % f->up;
            const int64_t group_end = high <= f->from + f->count ? INT64_MAX :
                f->count - (GROUP - 1) * (step + 1) - 2 * f->half;
            if (SUCCEEDED(e)) for (int64_t i = 0; i < n; i++) {
                // Work on several output frames in parallel. Within each channel
                // the taps still add up in exactly the same order as at the edges.
                const int64_t stride = f->up + GROUP - 1;
                const float *h = f->filter + (at + i) % f->up;
                int64_t taps = 2 * f->half;
                if (i + GROUP <= n && k >= 0 && k <= group_end) {
                    Audio sum[GROUP / 4] = {};
                    // Near 44.1 kHz the eight positions are consecutive
                    // except for one possible skip. Compute just the two
                    // start pointers and the location of that skip.
                    int64_t until = f->up - phase;
                    if (step == 1 && (GROUP - 1) * rem < until + f->up) {
                        const float *first = f->kept + 2 * k;
                        const float *second = first + 8 + 2 * (4 * rem >= until);
                        if (3 * rem >= until) filter_group(sum, first, second, h, stride, taps, 0, until, rem);
                        else if (4 * rem < until && 7 * rem >= until) filter_group(sum, first, second, h, stride, taps, 4, until, rem);
                        else filter_group(sum, first, second, h, stride, taps, -1, until, rem);
                        k += GROUP;
                        phase += GROUP * rem;
                        if (phase >= f->up) { phase -= f->up; k++; }
                        if (phase >= f->up) { phase -= f->up; k++; }
                    } else {
                        const float *at_frame[GROUP];
                        #pragma clang loop unroll(full)
                        for (int a = 0; a < GROUP; a++) {
                            at_frame[a] = f->kept + 2 * k;
                            k += step;
                            phase += rem;
                            if (phase >= f->up) { phase -= f->up; k++; }
                        }
                        filter_pairs(sum, at_frame, h, stride, taps);
                    }
                    memcpy(out + 2 * (done + i), sum, sizeof sum);
                    i += GROUP - 1;
                    continue;
                }
                float l = 0, r = 0;
                int64_t first = k < 0 ? -k : 0, end = 2 * f->half;
                if (k + end > f->count) end = f->count - k;
                for (int64_t j = first; j < end; j++) { l += h[j * stride] * f->kept[2 * (k + j)]; r += h[j * stride] * f->kept[2 * (k + j) + 1]; }
                out[2 * (done + i)] = l;
                out[2 * (done + i) + 1] = r;
                k += step;
                phase += rem;
                if (phase >= f->up) { phase -= f->up; k++; }
            }
        }
        if (FAILED(e)) return done ? done : -(int64_t)(e & 0x7FFFFFFF);
        done += n;
        f->at += n;
    }
    return done;
}

int32_t sm_file_seek(struct sm_file *f, uint64_t to) {
    f->at = to > (uint64_t)f->length ? f->length : (int64_t)to;
    return 0;
}

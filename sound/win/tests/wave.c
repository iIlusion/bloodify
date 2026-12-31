// Exercise the Windows file reader without speakers, guest data or an installed codec.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <windows.h>

static HANDLE fixture, blocked, resume;
static volatile LONG stall;
static BOOL test_read(HANDLE h, void *data, DWORD n, DWORD *got, OVERLAPPED *async) {
    if (h == fixture && InterlockedExchange(&stall, 0)) {
        SetEvent(blocked);
        assert(WaitForSingleObject(resume, 5000) == WAIT_OBJECT_0);
    }
    return ReadFile(h, data, n, got, async);
}

#define ReadFile test_read
#include "../files.c"
#undef ReadFile
static uint8_t riff[128];

static void write_at(size_t at, uint32_t n) { memcpy(riff + at, &n, 4); }

static void seek_to(int64_t at) {
    LARGE_INTEGER offset = {.QuadPart = at};
    assert(SetFilePointerEx(fixture, offset, NULL, FILE_BEGIN));
}

static bool load(struct sm_file *f, struct sm_file_info *info, DWORD size) {
    seek_to(0);
    DWORD written;
    assert(WriteFile(fixture, riff, size, &written, NULL) && written == size);
    assert(SetEndOfFile(fixture));
    seek_to(12);
    memset(f, 0, sizeof *f);
    memset(info, 0, sizeof *info);
    return direct_wave(f, fixture, riff, info);
}

static WAVEFORMATEX format(uint16_t tag, uint16_t bits, uint16_t channels) {
    uint16_t frame = bits / 8 * channels;
    return (WAVEFORMATEX){tag, channels, RATE, RATE * frame, frame, bits, 0};
}

static void mono(void) {
    struct sm_file f;
    struct sm_file_info info;
    memcpy(riff, "RIFF\0\0\0\0WAVEJUNK", 16);
    write_at(4, 60);
    write_at(16, 3);
    memcpy(riff + 20, "abc\0fmt ", 8);
    write_at(28, 16);
    WAVEFORMATEX pcm = format(WAVE_FORMAT_PCM, 8, 1);
    memcpy(riff + 32, &pcm, 16);
    memcpy(riff + 48, "data", 4);
    write_at(52, 3);
    riff[56] = 0; riff[57] = 128; riff[58] = 255;
    memcpy(riff + 60, "JUNK", 4);
    write_at(64, 0);
    assert(load(&f, &info, 68) && SUCCEEDED(set_up(&f, &info)));
    assert(f.wave == fixture && !f.kept && !f.reader && !f.filter);
    assert(info.frames == 3 && info.rate == RATE && info.channels == 1 && info.bits == 8);
    float buf[8] = {0, 0, 0, 0, 0, 0, 123, 123};
    assert(sm_file_read(&f, buf, 8) == 3);
    assert(buf[0] == -1 && buf[1] == -1 && buf[2] == 0 && buf[3] == 0);
    assert(buf[4] == 127.0f / 128 && buf[5] == buf[4] && buf[6] == 123 && buf[7] == 123);
    assert(sm_file_read(&f, buf, 8) == 0);
    assert(sm_file_seek(&f, 2) == 0 && sm_file_read(&f, buf, 8) == 1 && buf[0] == buf[4]);
    assert(sm_file_seek(&f, UINT64_MAX) == 0 && sm_file_read(&f, buf, 2) == 0);
    assert(sm_file_seek(&f, 0) == 0);
    seek_to(57);
    assert(SetEndOfFile(fixture));
    assert(sm_file_read(&f, buf, 8) < 0);
    wave_free(f.cache);

    assert(!load(&f, &info, 58));
    write_at(52, 13); // extends past RIFF
    assert(!load(&f, &info, 68));
    write_at(52, 0);
    assert(!load(&f, &info, 68));
    write_at(52, 3);
    write_at(16, UINT32_MAX);
    assert(!load(&f, &info, 68));
    write_at(16, 3);
    write_at(28, 15);
    assert(!load(&f, &info, 68));
    write_at(28, 16);
    riff[44] = 0; // block alignment
    assert(!load(&f, &info, 68));
}

static void extended(void) {
    struct sm_file f;
    struct sm_file_info info;
    memcpy(riff, "RIFF\0\0\0\0WAVEfmt ", 16);
    write_at(4, 76);
    write_at(16, 40);
    WAVEFORMATEXTENSIBLE ext = {.Format = format(WAVE_FORMAT_EXTENSIBLE, 32, 2),
        .Samples.wValidBitsPerSample = 32, .SubFormat = MFAudioFormat_Float, .dwChannelMask = 3};
    ext.Format.cbSize = 22;
    memcpy(riff + 20, &ext, 40);
    memcpy(riff + 60, "data", 4);
    write_at(64, 16);
    float sound[] = {0.125f, -0.25f, -1, 1}, buf[4] = {};
    memcpy(riff + 68, sound, 16);
    assert(load(&f, &info, 84) && SUCCEEDED(set_up(&f, &info)));
    assert(info.frames == 2 && f.is_float && info.bit_rate == RATE * 8 * 8);
    assert(sm_file_read(&f, buf, 4) == 2 && !memcmp(sound, buf, 16));
    wave_free(f.cache);

    write_at(64, 15); // not a whole frame
    assert(!load(&f, &info, 84));
    write_at(64, 16);
    ext.dwChannelMask = 12;
    memcpy(riff + 20, &ext, 40);
    assert(!load(&f, &info, 84));
    ext.dwChannelMask = 3;
    ext.Samples.wValidBitsPerSample = 24;
    memcpy(riff + 20, &ext, 40);
    assert(!load(&f, &info, 84));
    ext.Samples.wValidBitsPerSample = 32;
    ext.SubFormat = MFAudioFormat_AAC;
    memcpy(riff + 20, &ext, 40);
    assert(!load(&f, &info, 84));
}

static float value(DWORD frame) { return ((int)(frame & 255) - 128) / 128.0f; }

// Hold the next disk read in the worker. All previously filled pieces must
// remain immediately readable in order. Continue for more than two wraps.
static void stalled_disk(void) {
    const DWORD piece = RATE / 2, frames = 15 * piece + 243;
    WAVEFORMATEX fmt = format(WAVE_FORMAT_PCM, 8, 1);
    memcpy(riff, "RIFF\0\0\0\0WAVEfmt ", 16);
    write_at(4, 36 + frames + 1);
    write_at(16, 16);
    memcpy(riff + 20, &fmt, 16);
    memcpy(riff + 36, "data", 4);
    write_at(40, frames);
    DWORD n;
    seek_to(0);
    assert(WriteFile(fixture, riff, 44, &n, NULL) && n == 44);
    uint8_t *data = malloc(frames + 1);
    assert(data);
    for (DWORD i = 0; i <= frames; i++) data[i] = (uint8_t)i;
    assert(WriteFile(fixture, data, frames + 1, &n, NULL) && n == frames + 1);
    free(data);
    assert(SetEndOfFile(fixture));
    seek_to(12);
    struct sm_file f = {};
    struct sm_file_info info = {};
    assert(direct_wave(&f, fixture, riff, &info) && SUCCEEDED(set_up(&f, &info)));
    assert(f.cache->job && info.frames == frames && f.cache->piece == piece);
    blocked = CreateEventW(NULL, FALSE, FALSE, NULL);
    resume = CreateEventW(NULL, FALSE, FALSE, NULL);
    assert(blocked && resume);
    float *buf = malloc(piece * 2 * sizeof(float));
    assert(buf);
    for (DWORD k = 0; k < 16; k++) {
        if (k == 1) InterlockedExchange(&stall, 1);
        int64_t got = sm_file_read(&f, buf, 2 * piece);
        assert(got == (k < 15 ? piece : 243));
        if (!k) WaitForThreadpoolWorkCallbacks(f.cache->job, FALSE);
        if (k == 1) assert(WaitForSingleObject(blocked, 5000) == WAIT_OBJECT_0);
        if (k == WAVE_SLOTS - 1) SetEvent(resume);
        for (int64_t i = 0; i < got; i++) {
            assert(buf[2 * i] == value(k * piece + (DWORD)i));
            assert(buf[2 * i + 1] == buf[2 * i]);
        }
    }
    assert(sm_file_read(&f, buf, 2) == 0);
    for (DWORD i = 1; i <= 40; i++) {
        DWORD at = i * 47977 % frames;
        assert(sm_file_seek(&f, at) == 0);
        assert(sm_file_read(&f, buf, 2) == 1 && buf[0] == value(at));
    }
    wave_free(f.cache);
    free(buf);
    CloseHandle(resume);
    CloseHandle(blocked);
}

// Compare real sliding reads to a full in-memory copy of the same samples.
// Uneven requests exercise every overlap, including jumps between buffers.
static void streaming(void) {
    const DWORD frames = 65539;
    const int rates[] = {8000, 22050, 32000, 48000, 96000, 192000};
    const size_t sizes[] = {1, 9, 127, 1025, 2048, 47, 781};
    uint8_t *raw = malloc(frames + 1);
    float *samples = malloc(2 * frames * sizeof(float));
    assert(raw && samples);
    for (DWORD i = 0; i < frames; i++) {
        raw[i] = (uint8_t)((i * 19937u) ^ (i >> 11));
        samples[2 * i] = samples[2 * i + 1] = value(raw[i]);
    }
    raw[frames] = 0;
    memcpy(riff, "RIFF\0\0\0\0WAVEfmt ", 16);
    write_at(4, 36 + frames + 1);
    write_at(16, 16);
    memcpy(riff + 36, "data", 4);
    write_at(40, frames);
    float block[4096], expected[4096];
    for (size_t i = 0; i < sizeof rates / sizeof *rates; i++) {
        WAVEFORMATEX fmt = format(WAVE_FORMAT_PCM, 8, 1);
        fmt.nSamplesPerSec = fmt.nAvgBytesPerSec = rates[i];
        memcpy(riff + 20, &fmt, 16);
        DWORD n;
        seek_to(0);
        assert(WriteFile(fixture, riff, 44, &n, NULL) && n == 44);
        assert(WriteFile(fixture, raw, frames + 1, &n, NULL) && n == frames + 1);
        assert(SetEndOfFile(fixture));
        seek_to(12);
        struct sm_file f = {};
        struct sm_file_info info = {};
        assert(direct_wave(&f, fixture, riff, &info) && SUCCEEDED(set_up(&f, &info)));
        assert(f.span <= f.capacity && f.filter && f.kept);
        struct sm_file reference = f;
        reference.count = frames;
        reference.kept = samples;
        reference.ended = true;
        for (unsigned pass = 0; pass < 2; pass++) {
            for (unsigned j = 0; j < (pass ? 49u : 1024u); j++) {
                if (pass) {
                    uint64_t to = (j * 47977u) % info.frames;
                    assert(!sm_file_seek(&f, to) && !sm_file_seek(&reference, to));
                }
                size_t count = sizes[j % (sizeof sizes / sizeof *sizes)] * 2;
                int64_t got = sm_file_read(&f, block, count);
                assert(got >= 0 && got == sm_file_read(&reference, expected, count));
                assert(f.count <= f.capacity);
                assert(!memcmp(block, expected, 2 * (size_t)got * sizeof(float)));
                if (!got) break;
            }
            if (!pass) assert(f.at == f.length);
        }
        wave_free(f.cache);
        free(f.filter);
        free(f.kept);
    }
    free(samples);
    free(raw);
}

// Silence in 40 complete MPEG-1 Layer III frames at 128 kbit/s. Let the
// FLAC probe run first, then check that MP3 restarts at the first header.
static void mp3(const wchar_t *name) {
    uint8_t frame[417] = {0xff, 0xfb, 0x90, 0x00};
    DWORD n;
    seek_to(0);
    for (int k = 0; k < 40; k++)
        assert(WriteFile(fixture, frame, sizeof frame, &n, NULL) && n == sizeof frame);
    assert(SetEndOfFile(fixture));
    uint8_t path[4 * MAX_PATH];
    int len = WideCharToMultiByte(CP_UTF8, 0, name, -1, (char *)path, sizeof path, NULL, NULL);
    assert(len > 1);

    struct sm_file *f = NULL;
    struct sm_file_info info = {};
    assert(sm_file_open(path, len - 1, &info, &f) == 0);
    assert(f && f->mp3 && info.frames == 40 * 1152);
    HANDLE opened = f->disk;
    DWORD flags;
    assert(GetHandleInformation(opened, &flags));
    float out[2048];
    assert(sm_file_read(f, out, 2048) == 1024);
    assert(sm_file_seek(f, 10000) == 0);
    assert(sm_file_read(f, out, 2048) == 1024);
    for (size_t i = 0; i < 2048; i++) assert(out[i] == 0.0f);
    sm_file_close(f);
    assert(!GetHandleInformation(opened, &flags));

    // Invalid streams still release the handle and return no decoder.
    seek_to(0);
    uint8_t bad[24] = {0};
    assert(WriteFile(fixture, bad, sizeof bad, &n, NULL) && n == sizeof bad);
    assert(SetEndOfFile(fixture));
    assert(sm_file_open(path, len - 1, &info, &f) != 0 && !f);
}

// Check every phase, including the tail used by vector loads after seeks.
// Compute each coefficient directly, independently of mirror and copy order.
static void filters(void) {
    const int rates[] = {8000, 11025, 32000, 44100, 47040, 47950, 48000, 88200, 96000, 192000};
    const double denominator = bessel(10);
    for (size_t r = 0; r < sizeof rates / sizeof *rates; r++) {
        struct sm_file f = {.rate = rates[r]};
        assert(plan_filter(&f));
        const double ratio = f.rate > RATE ? (double)RATE / f.rate : 1;
        const int64_t n = 2 * (int64_t)ceil(WIDTH / ratio);
        assert(n == 2 * f.half && f.up * f.rate == f.down * RATE);
        const int64_t stride = f.up + GROUP - 1;
        double taps[2 * ((WIDTH * 192000 + RATE - 1) / RATE)];
        assert((size_t)n <= sizeof taps / sizeof *taps);
        for (int64_t i = 0; i < stride; i++) {
            double phase = (double)(i * f.rate % RATE) / RATE, sum = 0;
            for (int64_t k = 0; k < n; k++) {
                double t = (double)(k - f.half + 1) - phase;
                taps[k] = filter_tap(t, (double)f.half, 0.95 * ratio, denominator);
                sum += taps[k];
            }
            for (int64_t k = 0; k < n; k++)
                assert(f.filter[k * stride + i] == (float)(taps[k] / sum));
        }
        free(f.filter);
        free(f.kept);
    }
}

// Keep one short, synthetic stereo clip in memory. Reads of a single
// frame use the scalar path. Larger reads use vectors between both edges.
static void resample(void) {
    const int rates[] = {8000, 22050, 32000, 44000, 47040, 48000, 50000, 88200, 96000, 192000};
    float samples[8192 * 2], block[2 * 1031], one[2];
    for (int i = 0; i < 8192 * 2; i++) samples[i] = (float)((i * 397) % 977 - 490) / 512;
    for (size_t i = 0; i < sizeof rates / sizeof *rates; i++) {
        struct sm_file f = {.native_frames = 8192, .count = 8192,
                            .ended = true, .rate = rates[i], .channels = 2};
        f.length = (f.native_frames * RATE + f.rate - 1) / f.rate;
        assert(plan_filter(&f));
        free(f.kept);
        f.kept = samples;
        for (int64_t start = 0; start < f.length;) {
            int64_t n = sm_file_read(&f, block, sizeof block / sizeof *block);
            assert(n > 0 && n <= 1031 && f.at == start + n);
            assert(sm_file_seek(&f, start) == 0);
            for (int64_t j = 0; j < n; j++) {
                assert(sm_file_read(&f, one, 2) == 1);
                assert(memcmp(one, block + j * 2, sizeof one) == 0);
            }
            start += n;
        }
        assert(sm_file_read(&f, one, 2) == 0);
        free(f.filter);
    }
}

int main(void) {
    filters();
    resample();
    wchar_t name[MAX_PATH];
    assert(GetTempFileNameW(L".", L"wav", 0, name));
    fixture = CreateFileW(name, GENERIC_READ | GENERIC_WRITE,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                          FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    assert(fixture != INVALID_HANDLE_VALUE);
    mono();
    extended();
    mp3(name);
    streaming();
    stalled_disk();
    CloseHandle(fixture);
    puts("MP3 and WAV: filters, streaming, samples, metadata, seeks, chunk bounds, truncation, fallback, stalled disk and queue wraps passed");
}

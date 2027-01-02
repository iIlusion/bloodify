// WASAPI packet layout, volume and ring boundaries. No devices or mixer changes.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include "../tap.c"

static void format(void) {
    const WAVEFORMATEXTENSIBLE wide = capture_format(true), pair = capture_format(false);
    assert(wide.Format.wFormatTag == WAVE_FORMAT_EXTENSIBLE && wide.Format.cbSize == 22);
    assert(wide.Format.nChannels == 8 && wide.Format.nBlockAlign == 32 && wide.dwChannelMask == 0x63f);
    assert(wide.Format.nAvgBytesPerSec == 44100 * 32 && wide.Samples.wValidBitsPerSample == 32);
    assert(wide.SubFormat.Data1 == WAVE_FORMAT_IEEE_FLOAT);
    assert(pair.Format.wFormatTag == WAVE_FORMAT_IEEE_FLOAT && pair.Format.cbSize == 0);
    assert(pair.Format.nChannels == 2 && pair.Format.nBlockAlign == 8 && pair.Format.nAvgBytesPerSec == 44100 * 8);
}

static void front_pair(struct sm_tap *t, size_t stride) {
    float in[8 * 1024], out[2 * 1024 + 2];
    for (unsigned i = 0; i < 1024; i++) {
        in[stride * i] = i % 3 ? i * (HUSH / 1024) : -0.0f;
        in[stride * i + 1] = i % 5 ? -(float)i * (HUSH / 1024) : 0.0f;
        // No gain, detection or crossfeed from the other six positions.
        for (size_t j = 2; j < stride; ++j) in[stride * i + j] = 1;
    }
    for (size_t n = 1; n <= 1024; n++) {
        t->read = t->written = RING - (n + 1) / 2;
        t->hushed = true;
        t->stray = false;
        t->sounded = 0;
        add(t, in, n, stride);
        assert(!t->stray && (t->sounded != 0) == (n != 1));
        out[0] = out[2 * n + 1] = 9;
        assert(sm_tap_read(t, out + 1, 2 * n) == n);
        assert(out[0] == 9 && out[2 * n + 1] == 9);
        for (size_t i = 0; i < n; i++) {
            for (size_t c = 0; c < 2; c++) {
                float wanted = in[stride * i + c] * (1 / HUSH);
                assert(fabsf(out[1 + 2 * i + c] - wanted) < 1e-6f);
            }
        }
    }
}

static void mixer_changed(struct sm_tap *t, size_t stride, size_t side) {
    float in[8 * 5] = {0}, out[10];
    in[0] = HUSH * 0.5f;
    in[4 * stride + side] = -4 * HUSH;
    t->read = t->written = RING - 2;
    t->hushed = true;
    t->stray = false;
    add(t, in, 5, stride);
    // Even the first sample must remain unamplified if the last one was loud.
    assert(t->stray && sm_tap_read(t, out, 10) == 5);
    assert(out[0] == in[0] && out[8 + side] == -4 * HUSH);
    t->stray = false;
    t->read = 0;
    t->written = RING - 1;
    add(t, in, 5, stride);
    assert(t->stray && t->written == RING && t->ring[2 * (RING - 1)] == in[0]);
}

// A mixer that can change while the capture thread holds its two references.
static AudioSessionState status;
static float level;
static HRESULT state_error, level_error;
static unsigned releases;

static HRESULT STDMETHODCALLTYPE get_state(IAudioSessionControl *s, AudioSessionState *out) {
    (void)s;
    *out = status;
    return state_error;
}

static HRESULT STDMETHODCALLTYPE get_level(ISimpleAudioVolume *v, float *out) {
    (void)v;
    *out = level;
    return level_error;
}

static ULONG STDMETHODCALLTYPE release_state(IAudioSessionControl *s) { (void)s; releases++; return 0; }
static ULONG STDMETHODCALLTYPE release_level(ISimpleAudioVolume *v) { (void)v; releases++; return 0; }

static void mixer_watch(void) {
    IAudioSessionControlVtbl sc = {.GetState = get_state, .Release = release_state};
    ISimpleAudioVolumeVtbl vc = {.GetMasterVolume = get_level, .Release = release_level};
    IAudioSessionControl session = {&sc};
    ISimpleAudioVolume volume = {&vc};
    struct sm_tap t = {.scanned = 7 * MS, .session = &session, .level = &volume, .hushed = true, .mute = true};
    status = AudioSessionStateActive;
    level = HUSH;
    const uint64_t next = t.scanned + 2000 * MS;
    assert(still_hushed(&t, next));
    assert(still_hushed(&t, t.scanned + 29999 * MS));
    assert(!still_hushed(&t, t.scanned + 30000 * MS));
    t.stray = true;
    assert(!still_hushed(&t, next));
    t.stray = false;
    t.hushed = false;
    assert(!still_hushed(&t, next));
    t.hushed = true;
    level = HUSH / 2;
    assert(!still_hushed(&t, next));
    level = 1;
    assert(!still_hushed(&t, next));
    level = HUSH;
    state_error = AUDCLNT_E_DEVICE_INVALIDATED;
    assert(!still_hushed(&t, next));
    state_error = S_OK;
    level_error = AUDCLNT_E_SERVICE_NOT_RUNNING;
    assert(!still_hushed(&t, next));
    level_error = S_OK;
    status = AudioSessionStateInactive;
    assert(!still_hushed(&t, next));
    status = AudioSessionStateExpired;
    assert(!still_hushed(&t, next));
    // Closing without an enumerator still gives both references back, exactly once.
    close_capture(&t);
    close_capture(&t);
    assert(releases == 2 && !t.session && !t.level && !t.hushed);
}

int main(void) {
    format();
    mixer_watch();
    struct sm_tap *t = sm_tap_new(0, false);
    assert(t);
    for (size_t stride = 2; stride <= 8; stride *= 4) {
        front_pair(t, stride);
        mixer_changed(t, stride, 0);
        mixer_changed(t, stride, 1);
    }
    sm_tap_free(t);
    puts("OK: stereo and surround capture, channel separation, ring wrap, mixer changes and session lifetime");
}

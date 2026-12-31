// Exercise both WASAPI ring sizes without opening a device. Run separately, never link with the app.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include "../speaker.c"

static float left(uint64_t n) { return (float)(n % 123457) * 0.000004f; }

static void put(float *p, uint64_t first, uint64_t frames) {
    for (uint64_t i = 0; i < frames; ++i) {
        p[2 * i] = left(first + i);
        p[2 * i + 1] = -p[2 * i];
    }
}

static void check(const float *p, uint64_t first, uint64_t frames) {
    for (uint64_t i = 0; i < frames; ++i) {
        assert(p[2 * i] == left(first + i));
        assert(p[2 * i + 1] == -p[2 * i]);
    }
}

static void wrapped(uint64_t room, uint64_t frames) {
    struct sm_speaker *s = sm_speaker_new(room);
    assert(s && s->capacity == room + BRIEF);
    sm_speaker_play(s, true);
    const uint64_t n = s->capacity;
    const uint64_t first = frames > n ? frames - n : 0;
    for (uint64_t i = first; i < frames; ++i) put(s->ring + 2 * (i % n), i, 1);
    s->written = frames;
    s->read = frames > room ? frames - room : 0;
    // A write in progress postpones the change without blocking.
    assert(TryAcquireSRWLockExclusive(&s->layout));
    keep_history(s);
    assert(s->extend && s->capacity == n);
    ReleaseSRWLockExclusive(&s->layout);
    keep_history(s);
    keep_history(s);
    assert(!s->extend && s->capacity == room + KEPT);
    go_back(s, 0);
    assert(s->read == first);
    float block[2 * 877];
    s->fade = s->level = 1;
    while (s->read < frames) {
        uint64_t start = s->read;
        uint32_t part = frames - start > 877 ? 877 : (uint32_t)(frames - start);
        render(s, block, part, 0);
        check(block, start, part);
    }
    assert(s->underruns == 0);
    sm_speaker_free(s);
}

// Check the scaled and unscaled paths with odd lengths, unaligned output
// and both halves of a wrap. Neither path may touch another frame.
static void volume(void) {
    struct sm_speaker *s = sm_speaker_new(2048);
    assert(s);
    sm_speaker_play(s, true);
    float input[4096], output[4098];
    const float levels[] = {0.0f, 0.23f, 0.5f, 1.0f};
    for (unsigned k = 0; k < sizeof(levels) / sizeof(levels[0]); ++k) {
        s->level = levels[k];
        s->volume = levels[k];
        s->fade = 1;
        for (uint32_t n = 1; n <= 2048; ++n) {
            uint64_t start = s->capacity - (n + 1) / 2;
            s->read = s->written = start;
            put(input, start, n);
            assert(sm_speaker_write(s, input, 2 * n) == n);
            output[0] = output[2 * n + 1] = -2.0f;
            render(s, output + 1, n, 0);
            assert(s->read == start + n && !s->underruns && !s->missing);
            assert(output[0] == -2.0f && output[2 * n + 1] == -2.0f);
            for (uint32_t j = 0; j < 2 * n; ++j) {
                float expected = input[j] * levels[k];
                assert(memcmp(&output[j + 1], &expected, sizeof expected) == 0);
            }
        }
    }
    sm_speaker_free(s);
}

static void steady(uint64_t switch_at) {
    struct sm_speaker *s = sm_speaker_new(8820);
    assert(s);
    sm_speaker_play(s, true);
    s->fade = s->level = 1;
    uint64_t from = 0;
    bool grew = false;
    float x[4096];
    bool replayed = false;
    for (unsigned j = 0; j < 4500; ++j) {
        while (s->written - s->read < 8820) {
            put(x, s->written, 2048);
            assert(sm_speaker_write(s, x, 4096));
        }
        if (!grew && s->read >= switch_at) {
            from = s->read > 4000 ? s->read - 4000 : 0;
            keep_history(s);
            grew = true;
        }
        if (grew && !replayed && s->read > from + 85000) {
            go_back(s, from);
            assert(s->read == from);
            s->fade = s->level = 1;
            replayed = true;
        }
        uint64_t before = s->read;
        uint32_t n = 1 + (j * 11) % 963;
        render(s, x, n, (uint64_t)j * 10000000);
        check(x, before, n);
    }
    assert(grew == replayed);
    assert(!s->starved && !s->underruns && !s->missing);
    sm_speaker_free(s);
}

// A fake shared-mode endpoint: each query consumes exactly the chosen
// number of frames. The contents and positions must match for both cadences.
static UINT32 waiting, asked;
static float rendered[1764 * 2];

static HRESULT STDMETHODCALLTYPE padding(IAudioClient *unused, UINT32 *out) {
    (void)unused;
    *out = waiting;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE get_block(IAudioRenderClient *unused, UINT32 n, BYTE **out) {
    (void)unused;
    assert(n <= 1764 && n + waiting == 1764);
    asked = n;
    *out = (BYTE *)rendered;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE release_block(IAudioRenderClient *unused, UINT32 n, DWORD flags) {
    (void)unused;
    assert(n == asked && !flags);
    return S_OK;
}

static void fill_to(struct sm_speaker *s, UINT32 queued) {
    uint64_t start = s->read;
    waiting = queued;
    assert(fill(s) == S_OK);
    assert(s->read == start + s->size - queued);
    check(rendered, start, s->size - queued);
}

static void cadence(void) {
    assert(!enough_room(1764, 0) && !enough_room(1764, -1));
    assert(!enough_room(1763, 100000) && !enough_room(1764, 100001));
    assert(enough_room(1764, 100000) && enough_room(1764, 50000));
    IAudioClientVtbl calls = {.GetCurrentPadding = padding};
    IAudioClient client = {.lpVtbl = &calls};
    IAudioRenderClientVtbl io = {.GetBuffer = get_block, .ReleaseBuffer = release_block};
    IAudioRenderClient sink = {.lpVtbl = &io};
    struct sm_speaker *s = sm_speaker_new(8820);
    assert(s);
    s->client = &client;
    s->render = &sink;
    s->size = 1764;
    s->batch = true;
    sm_speaker_play(s, true);
    s->fade = s->level = 1;
    put(s->ring, 0, s->room);
    s->written = s->room;

    // Initial fill, then four warm-up events.
    fill_to(s, 0);
    assert(s->batch && !steady_output(s));
    for (int i = 0; i < 4; ++i) fill_to(s, 1323);
    assert(steady_output(s));
    fill_to(s, 882);
    assert(steady_output(s));

    s->playing = false;
    assert(!steady_output(s));
    s->playing = true;
    s->hold = true;
    assert(!steady_output(s));
    s->hold = false;
    s->doubt_since = 1;
    assert(!steady_output(s));
    s->doubt_since = 0;
    s->starved = true;
    assert(!steady_output(s));
    s->starved = false;
    s->volume = 0.5f;
    assert(!steady_output(s));
    s->volume = 1;
    s->fade = 0.5f;
    assert(!steady_output(s));
    s->fade = 1;
    s->flushed = s->written;
    assert(!steady_output(s));
    s->flushed = 0;
    assert(steady_output(s));

    // A late pass permanently restores events for this endpoint connection.
    fill_to(s, 441);
    assert(!s->batch && !steady_output(s));
    fill_to(s, 1323);
    assert(!steady_output(s) && !s->underruns && !s->missing);
    s->client = NULL;
    s->render = NULL;
    sm_speaker_free(s);
}

int main(void) {
    cadence();
    volume();
    const uint64_t rooms[] = {1, 3000, 8820, 17640, 44100};
    unsigned cases = 0;
    for (size_t k = 0; k < sizeof(rooms) / sizeof(rooms[0]); ++k) {
        uint64_t sizes[] = {0, 1, rooms[k] - 1, rooms[k], rooms[k] + BRIEF - 1, rooms[k] + BRIEF,
            rooms[k] + KEPT - 1, rooms[k] + KEPT, rooms[k] + KEPT + 1, 9876543210ull};
        for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
            wrapped(rooms[k], sizes[i]);
            ++cases;
        }
    }
    steady(1);
    steady(883313);
    steady(UINT64_C(10000000));
    printf("%u wrap cases, 8192 volume cases and 3 long playbacks passed\n", cases);
}

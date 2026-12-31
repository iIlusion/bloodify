// The speaker: a ring that Blood writes, and a thread that carries it to Windows' sound (WASAPI).
//
// What happens to the samples (`render`, the fades, what was heard when) is word for word that of `mac/speaker.c`; a
// change there belongs here too. Around it one thread does all: it opens the output, fills it whenever there is room, and
// looks at the wishes (play, volume, flush), which are atomics. Nobody waits for it.
//
// It stays on the output it was opened on. So when headphones go away, nothing can sound from the loudspeakers before
// somebody asks for it.
#include "../mac/sound_mac.h"
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>
#include <malloc.h>
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#define RATE 44100
#define FADE 441  // frames of a pause, a resume and a flush: 10 ms
#define SWEEP 882 // frames for the volume from 0 to 1: 20 ms
#define TAIL 220  // frames in which the last sample dies away when nothing follows it: 5 ms
#define MOMENTS 256
#define BRIEF (RATE / 8) // ordinary devices only need the frames ahead of the ear
#define KEPT (3 * RATE)  // keep more for long latencies and while a change of device is in doubt

#define MS 1000000ull // in ns
// When another output becomes the default, it may be a choice, or the old one may be going away.
// Until this has passed the old one plays on, and if it goes in that time, that was why.
#define DOUBT (1000 * MS)
#define NAP (500 * MS)     // from the end of a pause's fade to letting the device sleep
#define TRY (100 * MS)     // between tries to start while Windows settles
#define TRIES (6000 * MS)  // how long to try
#define WATCH (500 * MS)   // between checks while the default output is changing
#define CHECK (30000 * MS) // guard against a missed notification (e.g. an audio service restart)
#define DRAIN (1000 * MS)  // the longest wait for the last frames before a change of device
#define LEAD 400000        // how far ahead the device is filled, in units of 100 ns: 40 ms

// Atomics that work on another core's cache lines side by side slow each other down.
#define APART _Alignas(128)

// A run of frames given to the device, and when the first of them reaches it.
struct moment {
    _Atomic uint64_t stamp; // odd while it is being written
    _Atomic uint64_t first, count, at;
};

struct sm_speaker {
    float *ring;
    uint64_t capacity; // room plus history, in frames
    SRWLOCK layout; // only the writer and a one-time extension take it, neither waits
    uint64_t earliest; // earliest frame copied during the extension
    bool extend;
    uint64_t room; // most frames that may lie in the ring

    // The caller's side. Counts of frames since the beginning, so they only grow.
    APART _Atomic uint64_t written;
    _Atomic uint64_t flushed; // everything before this frame is to be dropped
    _Atomic uint64_t last;    // no more is coming after this frame
    _Atomic bool playing;
    _Atomic float volume;
    _Atomic uint64_t floor; // the latest answer of `heard`

    // The thread's side.
    APART _Atomic uint64_t read;
    _Atomic uint64_t moment_count;
    _Atomic uint64_t underruns, missing;
    _Atomic bool quiet;  // has faded out
    _Atomic uint64_t beats; // how often it ran
    float fade;         // 0 silent, 1 open
    float level;        // the volume on its way
    float before[2];    // the last frame given out
    float tail[2];      // where the sound broke off, and how much of its dying away is left
    uint32_t tail_left;
    bool starved;
    uint64_t dropped;   // the last flush that was done
    struct moment moments[MOMENTS];

    // Set by the thread.
    APART _Atomic bool hold;        // fade out and wait, though the wish is to play
    _Atomic uint64_t forgotten; // moments before this one no longer count
    _Atomic bool closing, unplugged;
    _Atomic int32_t error;
    _Atomic uint64_t latency; // ns from the callback's time to the ear

    HANDLE thread, wish, room_there, ready;
    bool raw, prepared;
    _Atomic uint64_t prepare_until;
    int32_t first_error;
    IMMDeviceEnumerator *all;
    IMMDevice *device;
    wchar_t *id; // of `device`
    IAudioClient *client;
    IAudioRenderClient *render;
    uint32_t size;          // of the device's buffer, in frames
    bool batch;             // room for two engine passes between writes
    uint64_t started_beats; // `beats` when it was started
    bool watching;
    uint64_t generation;
    uint64_t looked, doubt_since, doubt_frame, hold_since, idle_since, tries_since;
};

static uint64_t now_ns(void) {
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    // Common Windows clock. Other hosts keep the quotient and remainder path.
    if (f.QuadPart == 10000000) return (uint64_t)t.QuadPart * 100;
    return (uint64_t)(t.QuadPart / f.QuadPart) * 1000000000ull + (uint64_t)(t.QuadPart % f.QuadPart) * 1000000000ull / (uint64_t)f.QuadPart;
}

// ---- What becomes of the samples ----

static void remember(struct sm_speaker *s, uint64_t first, uint64_t count, uint64_t at) {
    if (!count) return;
    uint64_t n = atomic_load_explicit(&s->moment_count, memory_order_relaxed);
    struct moment *m = &s->moments[n % MOMENTS];
    atomic_store_explicit(&m->stamp, 2 * n + 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    atomic_store_explicit(&m->first, first, memory_order_relaxed);
    atomic_store_explicit(&m->count, count, memory_order_relaxed);
    atomic_store_explicit(&m->at, at, memory_order_relaxed);
    atomic_store_explicit(&m->stamp, 2 * n + 2, memory_order_release);
    atomic_store_explicit(&s->moment_count, n + 1, memory_order_release);
}

// One frame towards `open`. Smooth at both ends.
static float step_fade(struct sm_speaker *s, bool open) {
    const float step = 1.0f / FADE;
    if (open) s->fade = s->fade + step < 1 ? s->fade + step : 1;
    else s->fade = s->fade - step > 0.5f * step ? s->fade - step : 0;
    return s->fade * s->fade * (3 - 2 * s->fade);
}

static float step_level(struct sm_speaker *s, float want) {
    const float step = 1.0f / SWEEP;
    if (s->level < want) s->level = s->level + step < want ? s->level + step : want;
    else if (s->level > want) s->level = s->level - step > want ? s->level - step : want;
    return s->level;
}

// Plays up to `n` frames from the ring, fading towards `open`; ends early when it is closed.
// In stable playback the volume is constant and the device samples
// never overlap the ring.
__attribute__((target("avx2")))
static void scaled(float *restrict out, const float *restrict in, uint64_t n, float gain) {
    for (uint64_t i = 0; i < n; ++i) out[i] = in[i] * gain;
}

static uint32_t play(struct sm_speaker *s, float *out, uint64_t from, uint32_t n, bool open) {
    float want = atomic_load_explicit(&s->volume, memory_order_relaxed);
    if (s->fade == 0) s->level = want; // nobody hears it jump
    uint64_t at = from % s->capacity;
    uint32_t i = 0;
    while (i < n) {
        if (open && s->fade == 1 && s->level == want) {
            // The usual case: whole pieces.
            uint64_t piece = s->capacity - at < n - i ? s->capacity - at : n - i;
            if (want == 1) memcpy(out + 2 * i, s->ring + 2 * at, piece * 8);
            else scaled(out + 2 * i, s->ring + 2 * at, 2 * piece, want);
            i += (uint32_t)piece;
            at = 0; // either the piece reached the end of the ring or we're done
            continue;
        }
        if (!open && s->fade == 0) break;
        float gain = step_fade(s, open) * step_level(s, want);
        const float *in = s->ring + 2 * at;
        out[2 * i] = in[0] * gain;
        out[2 * i + 1] = in[1] * gain;
        if (++at == s->capacity) at = 0;
        i++;
    }
    return i;
}

// Adds what is left of the tail to the frames `from` to `to`, whatever is there: silence or a new start.
static void add_tail(struct sm_speaker *s, float *out, uint32_t from, uint32_t to) {
    for (uint32_t i = from; i < to && s->tail_left; i++) {
        float gain = (float)--s->tail_left / TAIL;
        out[2 * i] += s->tail[0] * gain;
        out[2 * i + 1] += s->tail[1] * gain;
    }
}

// The sound ends before frame `i` without having faded: its last sample shall die away, not fall.
static void break_off(struct sm_speaker *s, const float *out, uint32_t i) {
    if (s->fade == 0) return;
    s->tail[0] = i ? out[2 * i - 2] : s->before[0];
    s->tail[1] = i ? out[2 * i - 1] : s->before[1];
    s->tail_left = TAIL;
    s->fade = 0;
}

// Fills `out` with `n` frames, the first of which reaches the device at `at` (ns).
static void render(struct sm_speaker *s, float *out, uint32_t n, uint64_t at) {
    uint64_t read = atomic_load_explicit(&s->read, memory_order_relaxed);
    bool playing = atomic_load_explicit(&s->playing, memory_order_acquire) &&
                   !atomic_load_explicit(&s->hold, memory_order_acquire);
    // First `flushed`, then `written`: what was written is never less than what was flushed.
    uint64_t flushed = atomic_load_explicit(&s->flushed, memory_order_acquire);
    uint64_t written = atomic_load_explicit(&s->written, memory_order_acquire);

    uint32_t done = 0;
    bool dropping = flushed != s->dropped;
    if (dropping) {
        // Fade out over what is about to be dropped, then go on behind it.
        uint64_t old = flushed - read;
        uint32_t k = play(s, out, read, old < n ? (uint32_t)old : n, false);
        remember(s, read, k, at);
        add_tail(s, out, 0, k);
        done = k;
        if (s->fade == 0 || k == old) {
            break_off(s, out, k);
            read = s->dropped = flushed;
            dropping = s->starved = false;
        } else {
            read += k;
        }
    }
    if (done < n && !dropping) {
        uint64_t have = written - read;
        uint32_t want = have < n - done ? (uint32_t)have : n - done;
        uint32_t k = play(s, out + 2 * done, read, want, playing);
        remember(s, read, k, at + (uint64_t)done * 1000000000 / RATE);
        add_tail(s, out, done, done + k);
        if (k) s->starved = false;
        read += k;
        done += k;
        bool finished = atomic_load_explicit(&s->last, memory_order_relaxed) == written;
        // Before the first frame after a flush nobody misses anything yet.
        if (done < n && playing && !finished && read > flushed) {
            if (!s->starved) atomic_fetch_add_explicit(&s->underruns, 1, memory_order_relaxed);
            atomic_fetch_add_explicit(&s->missing, n - done, memory_order_relaxed);
            s->starved = true;
        }
    }
    if (done < n) {
        break_off(s, out, done);
        memset(out + 2 * done, 0, (size_t)(n - done) * 8);
        add_tail(s, out, done, n);
    }
    if (n) memcpy(s->before, out + 2 * n - 2, sizeof s->before);
    atomic_store_explicit(&s->quiet, s->fade == 0 && s->tail_left == 0, memory_order_relaxed);
    atomic_store_explicit(&s->read, read, memory_order_release);
}

// ---- The caller's side ----

struct sm_speaker *sm_speaker_new(uint64_t room) {
    // Keep space for the full queue independently of how much history is needed.
    if (room > SIZE_MAX / (2 * sizeof(float)) - KEPT) return NULL;
    uint64_t size = room + BRIEF;
    struct sm_speaker *s = _aligned_malloc(sizeof *s, 128);
    if (!s) return NULL;
    memset(s, 0, sizeof *s);
    s->ring = calloc(size, 8);
    if (!s->ring) { _aligned_free(s); return NULL; }
    InitializeSRWLock(&s->layout);
    s->capacity = size;
    s->room = room;
    s->last = UINT64_MAX;
    s->volume = 1;
    s->quiet = true;
    return s;
}

// Called on the reader's thread. Nothing changes on the ordinary render path.
// Keep absolute frame numbers across both wraps, including any unplayed frames.
static void keep_history(struct sm_speaker *s) {
    uint64_t was = s->capacity, size = s->room + KEPT;
    if (was == size) return;
    s->extend = false;
    float *ring = malloc(size * 8);
    if (!ring) return; // keep the smaller history if the machine is out of memory
    if (!TryAcquireSRWLockExclusive(&s->layout)) {
        s->extend = true; // retry at the next buffer
        free(ring);
        return;
    }
    float *old = s->ring;
    uint64_t end = atomic_load_explicit(&s->written, memory_order_acquire);
    s->earliest = end > was ? end - was : 0;
    for (uint64_t i = s->earliest; i < end;) {
        uint64_t from = i % was, to = i % size, n = end - i;
        if (n > was - from) n = was - from;
        if (n > size - to) n = size - to;
        memcpy(ring + 2 * to, old + 2 * from, n * 8);
        i += n;
    }
    s->ring = ring;
    s->capacity = size;
    ReleaseSRWLockExclusive(&s->layout);
    free(old);
}

static void soon(struct sm_speaker *s);

uint64_t sm_speaker_write(struct sm_speaker *s, const float *in, size_t samples) {
    uint64_t written = atomic_load_explicit(&s->written, memory_order_relaxed);
    uint64_t used = written - atomic_load_explicit(&s->read, memory_order_acquire);
    uint64_t n = samples / 2;
    if (used >= s->room) return 0;
    if (n > s->room - used) n = s->room - used;
    if (!TryAcquireSRWLockExclusive(&s->layout)) return 0;
    uint64_t at = written % s->capacity, piece = s->capacity - at < n ? s->capacity - at : n;
    memcpy(s->ring + 2 * at, in, piece * 8);
    if (piece < n) memcpy(s->ring, in + 2 * piece, (n - piece) * 8);
    atomic_store_explicit(&s->written, written + n, memory_order_release);
    ReleaseSRWLockExclusive(&s->layout);
    return n;
}

// A paused prime doesn't request a device. Only an explicit play can do so.
void sm_speaker_prepare(struct sm_speaker *s) {
    s->prepare_until = now_ns() + 1500 * MS;
    soon(s);
}

void sm_speaker_play(struct sm_speaker *s, bool on) {
    if (on) {
        s->unplugged = false;
        s->error = 0;
    }
    s->playing = on;
    s->prepare_until = 0;
    soon(s);
}

void sm_speaker_flush(struct sm_speaker *s) {
    atomic_store_explicit(&s->flushed, atomic_load_explicit(&s->written, memory_order_relaxed), memory_order_release);
    soon(s);
}

void sm_speaker_finish(struct sm_speaker *s) { s->last = atomic_load_explicit(&s->written, memory_order_relaxed); }

void sm_speaker_volume(struct sm_speaker *s, float volume) {
    s->volume = volume > 1 ? 1 : volume > 0 ? volume : 0;
}

// The frame that sounds at `now`: the newest run that has begun by then says how far we are.
static uint64_t sounding(struct sm_speaker *s, uint64_t now) {
    uint64_t late = s->latency;
    now = now > late ? now - late : 0;
    uint64_t count = atomic_load_explicit(&s->moment_count, memory_order_acquire), oldest = 0;
    uint64_t forgotten = atomic_load_explicit(&s->forgotten, memory_order_acquire);
    for (uint64_t k = 1; k + forgotten <= count && k < MOMENTS - 8; k++) {
        struct moment *m = &s->moments[(count - k) % MOMENTS];
        uint64_t stamp = atomic_load_explicit(&m->stamp, memory_order_acquire);
        uint64_t first = atomic_load_explicit(&m->first, memory_order_relaxed);
        uint64_t frames = atomic_load_explicit(&m->count, memory_order_relaxed);
        uint64_t at = atomic_load_explicit(&m->at, memory_order_relaxed);
        atomic_thread_fence(memory_order_acquire);
        if (stamp != 2 * (count - k) + 2 || atomic_load_explicit(&m->stamp, memory_order_relaxed) != stamp) break;
        if (at <= now) {
            uint64_t gone = (now - at) >= 10000000000 ? frames : (now - at) * RATE / 1000000000;
            return first + (gone < frames ? gone : frames);
        }
        oldest = first;
    }
    return oldest;
}

// The same, but never less than an answer before: a change of device changes the latency, and what was
// heard stays heard. Only `go_back` takes it back.
static uint64_t heard_by(struct sm_speaker *s, uint64_t now) {
    uint64_t floor = atomic_load(&s->floor), at;
    do {
        at = sounding(s, now);
        if (at < floor) at = floor;
    } while (!atomic_compare_exchange_strong(&s->floor, &floor, at));
    return at;
}

void sm_speaker_state(struct sm_speaker *s, uint64_t now, struct sm_speaker_state *out) {
    uint64_t at = heard_by(s, now ? now : now_ns()), flushed = s->flushed;
    // `written` last: it is never behind the others.
    uint64_t read = s->read, written = s->written;
    out->heard = at > flushed ? at - flushed : 0;
    out->queued = written - (read > flushed ? read : flushed);
    if (out->queued > s->room + KEPT) out->queued = s->room + KEPT; // asked beside a busy writer
    out->underruns = s->underruns;
    out->missing = s->missing;
    out->latency_ns = s->latency;
    out->error = s->error;
    out->playing = s->playing;
    out->unplugged = s->unplugged;
}

void sm_speaker_pull(struct sm_speaker *s, float *out, size_t samples, uint64_t at) {
    keep_history(s); // the caller may simulate an arbitrary output latency
    render(s, out, (uint32_t)(samples / 2), at);
}

// Only while no device plays: the frames from `heard` on are to be played again. They were handed
// over, but the device never played them.
static void go_back(struct sm_speaker *s, uint64_t heard) {
    uint64_t read = s->read, most = s->capacity - s->room;
    if (heard + most < read) heard = read - most;
    if (heard < s->earliest) heard = s->earliest;
    if (heard > read) heard = read;
    // A flush was before or after it all; what it drops stays dropped.
    if (heard < s->dropped) heard = s->dropped;
    s->forgotten = s->moment_count;
    s->floor = heard;
    if (s->dropped != s->flushed) heard = s->dropped = s->flushed;
    s->read = heard;
    s->fade = 0;
    s->tail_left = 0;
    s->before[0] = s->before[1] = 0;
    s->starved = false;
    s->quiet = true;
}

void sm_speaker_unplug(struct sm_speaker *s) {
    s->playing = false;
    s->unplugged = true;
    go_back(s, heard_by(s, now_ns()));
}

// ---- The thread ----

static void soon(struct sm_speaker *s) { if (s->wish) SetEvent(s->wish); }

#define LET_GO(x) do { if (x) { (x)->lpVtbl->Release(x); (x) = NULL; } } while (0)

static const GUID ours_all = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const GUID ours_enum = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const GUID ours_client = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
static const GUID ours_client2 = {0x726778CD, 0xF60A, 0x4EDA, {0x82, 0xDE, 0xE4, 0x76, 0x10, 0xCD, 0x78, 0xAA}};
static const GUID ours_render = {0xF294ACFC, 0x3146, 0x4483, {0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2}};
static const GUID ours_float = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};

// A process-lifetime listener. The callbacks never wait, touch the speaker or hold a device.
// Each speaker checks the new default on its own thread, at the next buffer boundary.
static _Atomic uint64_t changes;
static HRESULT STDMETHODCALLTYPE watch_ask(IMMNotificationClient *self, REFIID id, void **out) {
    static const GUID watch_id = {0x7991EEC9, 0x7E89, 0x4D85, {0x83, 0x90, 0x6C, 0x70, 0x3C, 0xEC, 0x60, 0xC0}};
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualGUID(id, &IID_IUnknown) && !IsEqualGUID(id, &watch_id)) return E_NOINTERFACE;
    *out = self;
    self->lpVtbl->AddRef(self);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE watch_addref(IMMNotificationClient *) { return 2; }
static ULONG STDMETHODCALLTYPE watch_release(IMMNotificationClient *) { return 1; }
static HRESULT STDMETHODCALLTYPE watch_state(IMMNotificationClient *, LPCWSTR, DWORD) { return S_OK; }
static HRESULT STDMETHODCALLTYPE watch_device(IMMNotificationClient *, LPCWSTR) { return S_OK; }
static HRESULT STDMETHODCALLTYPE watch_property(IMMNotificationClient *, LPCWSTR, const PROPERTYKEY) { return S_OK; }
static HRESULT STDMETHODCALLTYPE watch_default(IMMNotificationClient *, EDataFlow flow, ERole role, LPCWSTR) {
    if (flow == eRender && role == eMultimedia) atomic_fetch_add_explicit(&changes, 1, memory_order_relaxed);
    return S_OK;
}
static IMMNotificationClientVtbl watch_table = {
    watch_ask, watch_addref, watch_release, watch_state, watch_device, watch_device, watch_default, watch_property
};
static IMMNotificationClient listener = {&watch_table};

static IMMDevice *default_device(struct sm_speaker *s) {
    IMMDevice *d = NULL;
    return SUCCEEDED(s->all->lpVtbl->GetDefaultAudioEndpoint(s->all, eRender, eMultimedia, &d)) ? d : NULL;
}

// Lets go of the device. What it was given and never played will be played again.
static void drop_device(struct sm_speaker *s, uint64_t heard) {
    if (s->client && !s->prepared) s->client->lpVtbl->Stop(s->client);
    s->prepared = false;
    go_back(s, heard);
    LET_GO(s->render);
    LET_GO(s->client);
    LET_GO(s->device);
    CoTaskMemFree(s->id);
    s->id = NULL;
    s->hold = false;
    s->doubt_since = 0;
}

// With four ordinary engine periods buffered, the thread can wait for a
// command instead of servicing every event. Short or unfamiliar endpoints
// stay on the event path.
static bool enough_room(UINT32 size, REFERENCE_TIME period) {
    return size >= RATE * 40 / 1000 && period > 0 && period <= 100000;
}

// Never delay a transport change, a fade, or recovery after a dropout.
static bool steady_output(const struct sm_speaker *s) {
    return s->batch && s->client && s->beats > s->started_beats + 4 &&
           s->playing && !s->hold && !s->doubt_since && !s->starved &&
           s->fade == 1 && s->level == s->volume && s->dropped == s->flushed;
}

// Gives the device as much as it has room for.
static HRESULT fill(struct sm_speaker *s) {
    UINT32 waits = 0;
    HRESULT e = s->client->lpVtbl->GetCurrentPadding(s->client, &waits);
    if (FAILED(e)) return e;
    // If scheduling left under 16 ms in reserve, use events for the rest
    // of this connection. The initial fill always starts empty.
    if (s->batch && s->beats != s->started_beats && waits < (RATE * 16 + 999) / 1000) s->batch = false;
    uint32_t n = s->size - waits;
    if (!n) return S_OK;
    BYTE *out;
    e = s->render->lpVtbl->GetBuffer(s->render, n, &out);
    if (FAILED(e)) return e;
    render(s, (float *)out, n, now_ns() + (uint64_t)waits * 1000000000 / RATE);
    atomic_fetch_add_explicit(&s->beats, 1, memory_order_relaxed);
    return s->render->lpVtbl->ReleaseBuffer(s->render, n, 0);
}

static HRESULT prepare_device(struct sm_speaker *s) {
    s->generation = atomic_load_explicit(&changes, memory_order_relaxed);
    s->looked = now_ns();
    s->device = default_device(s);
    if (!s->device) return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    HRESULT e = s->device->lpVtbl->GetId(s->device, &s->id);
    if (SUCCEEDED(e)) e = s->device->lpVtbl->Activate(s->device, &ours_client, CLSCTX_ALL, NULL, (void **)&s->client);
    IAudioClient2 *more = NULL;
    if (s->raw && SUCCEEDED(e) && SUCCEEDED(s->client->lpVtbl->QueryInterface(s->client, &ours_client2, (void **)&more))) {
        // An output that doesn't know it says no, and then plays it like anything else.
        AudioClientProperties p = {.cbSize = sizeof p, .eCategory = AudioCategory_Media, .Options = AUDCLNT_STREAMOPTIONS_RAW};
        more->lpVtbl->SetClientProperties(more, &p);
    }
    LET_GO(more);
    // Windows changes the rate and the channels to those of the device.
    WAVEFORMATEXTENSIBLE f = {
        .Format = {.wFormatTag = WAVE_FORMAT_EXTENSIBLE, .nChannels = 2, .nSamplesPerSec = RATE, .nAvgBytesPerSec = RATE * 8, .nBlockAlign = 8, .wBitsPerSample = 32, .cbSize = sizeof f - sizeof f.Format},
        .Samples.wValidBitsPerSample = 32, .dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT, .SubFormat = ours_float,
    };
    if (SUCCEEDED(e)) e = s->client->lpVtbl->Initialize(s->client, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, LEAD, 0, &f.Format, NULL);
    if (SUCCEEDED(e)) e = s->client->lpVtbl->SetEventHandle(s->client, s->room_there);
    if (SUCCEEDED(e)) e = s->client->lpVtbl->GetBufferSize(s->client, &s->size);
    if (SUCCEEDED(e)) e = s->client->lpVtbl->GetService(s->client, &ours_render, (void **)&s->render);
    REFERENCE_TIME late = 0;
    if (SUCCEEDED(e)) {
        HRESULT known = s->client->lpVtbl->GetStreamLatency(s->client, &late);
        if (SUCCEEDED(known)) s->latency = (uint64_t)late * 100;
        // The full device queue and its latency must fit with at least 25 ms to spare.
        uint64_t ahead = (uint64_t)s->size * 1000000000 / RATE;
        if (FAILED(known) || s->latency + ahead + 25 * MS > BRIEF * 1000000000ull / RATE) keep_history(s);
    }
    if (SUCCEEDED(e)) {
        REFERENCE_TIME period;
        s->batch = SUCCEEDED(s->client->lpVtbl->GetDevicePeriod(s->client, &period, NULL)) &&
                   enough_room(s->size, period);
        s->started_beats = s->beats;
    }
    return e;
}

static HRESULT start_device(struct sm_speaker *s) {
    HRESULT e = fill(s);
    if (SUCCEEDED(e)) {
        // A notification from the previous stream may still be pending.
        ResetEvent(s->room_there);
        e = s->client->lpVtbl->Start(s->client);
    }
    return e;
}

// The device failed under the music. Gone: pause, and keep what wasn't heard. Still there (its format was changed, or
// Windows' sound started anew): it is opened again.
static void lost(struct sm_speaker *s, uint64_t heard) {
    DWORD state = 0;
    bool there = SUCCEEDED(s->device->lpVtbl->GetState(s->device, &state)) && state == DEVICE_STATE_ACTIVE;
    // Someone who pressed play and got a device that was just going never heard it: that is no pause, but another try.
    if (!there && s->playing && s->beats > s->started_beats + 1) {
        s->playing = false;
        s->unplugged = true;
    }
    drop_device(s, heard);
}

static bool other_is_default(struct sm_speaker *s) {
    uint64_t generation = atomic_load_explicit(&changes, memory_order_relaxed);
    IMMDevice *d = default_device(s);
    wchar_t *id = NULL;
    // No answer means: ours is going, or nothing has changed.
    bool known = d && SUCCEEDED(d->lpVtbl->GetId(d, &id));
    bool other = known && wcscmp(id, s->id);
    if (known && !other) s->generation = generation;
    CoTaskMemFree(id);
    LET_GO(d);
    return other;
}

// One look at everything, and the next thing done. Answers how long to wait for news, in ns.
static uint64_t step(struct sm_speaker *s, uint64_t now) {
    if (s->extend) keep_history(s);
    if (s->prepared) {
        // No buffer has been sent to this endpoint yet. A pause, lost connection or
        // changed default must not leave us holding it or start sound by itself.
        if (s->dropped != s->flushed) go_back(s, s->flushed);
        uint64_t until = s->prepare_until;
        if (!s->playing && until > now && !s->closing) return until - now + MS - 1;
        bool changed = !s->watching || s->generation != atomic_load_explicit(&changes, memory_order_relaxed);
        if (!s->playing || (changed && other_is_default(s))) drop_device(s, s->floor);
        else {
            s->prepared = false;
            if (FAILED(start_device(s))) drop_device(s, s->floor);
        }
    } else if (s->client && FAILED(fill(s))) lost(s, s->doubt_since ? s->doubt_frame : heard_by(s, now));

    // Is another output the default now? Then off to that one, when ours still plays after a while.
    if (!s->playing) s->doubt_since = 0;
    else if (s->client && !s->hold && now - s->looked >= WATCH &&
             (!s->watching || s->doubt_since || now - s->looked >= CHECK ||
              s->generation != atomic_load_explicit(&changes, memory_order_relaxed))) {
        s->looked = now;
        if (!other_is_default(s)) s->doubt_since = 0;
        else if (!s->doubt_since) {
            s->doubt_since = now;
            s->doubt_frame = heard_by(s, now);
            keep_history(s);
        } else if (now - s->doubt_since >= DOUBT) {
            s->hold = true;
            s->hold_since = now;
        }
    }
    // On the way there: fade, let the last frames be heard, let go.
    if (s->hold && ((s->quiet && heard_by(s, now) >= s->read) || now - s->hold_since >= DRAIN)) drop_device(s, heard_by(s, now));

    if (s->playing && !s->client) {
        HRESULT e = prepare_device(s);
        if (SUCCEEDED(e)) e = start_device(s);
        if (FAILED(e)) {
            drop_device(s, heard_by(s, now));
            if (!s->tries_since) s->tries_since = now;
            if (now - s->tries_since < TRIES) return TRY;
            s->error = e;
            s->playing = false;
        }
    }
    s->tries_since = 0;
    if (s->playing) {
        s->idle_since = 0;
        return WATCH;
    }
    // Paused: let the fade reach the ear, then let the device sleep.
    if (s->client) {
        if (!s->idle_since) s->idle_since = now;
        if (now - s->idle_since < NAP + s->latency) return NAP / 5;
        drop_device(s, heard_by(s, now));
    }
    s->idle_since = 0;
    // No device to do it: drop what was flushed here.
    if (s->dropped != s->flushed) go_back(s, s->flushed);
    uint64_t until = s->prepare_until;
    if (until > now && !s->closing) {
        if (SUCCEEDED(prepare_device(s))) {
            s->prepared = true;
            return until - now + MS - 1;
        }
        s->prepare_until = 0;
        drop_device(s, s->floor);
    }
    return 0;
}

static DWORD WINAPI run(void *arg) {
    struct sm_speaker *s = arg;
    HRESULT com = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    HRESULT e = CoCreateInstance(&ours_all, NULL, CLSCTX_ALL, &ours_enum, (void **)&s->all);
    if (SUCCEEDED(e)) {
        IMMDevice *d = default_device(s);
        if (!d) e = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
        LET_GO(d);
    }
    if (SUCCEEDED(e)) s->watching = SUCCEEDED(s->all->lpVtbl->RegisterEndpointNotificationCallback(s->all, &listener));
    s->first_error = FAILED(e) ? e : 0;
    SetEvent(s->ready);
    DWORD task = 0;
    HANDLE pro = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
    while (SUCCEEDED(e) && !s->closing) {
        uint64_t begin = now_ns();
        uint64_t ns = step(s, begin);
        if (steady_output(s) && now_ns() - begin < 2 * MS) {
            // Keep WASAPI's event for fallback. Pause, flush and shutdown
            // still interrupt this wait immediately on their own event.
            WaitForSingleObject(s->wish, 15);
            continue;
        }
        HANDLE news[2] = {s->wish, s->room_there};
        WaitForMultipleObjects(2, news, FALSE, ns ? (DWORD)(ns / MS) : INFINITE);
    }
    if (pro) AvRevertMmThreadCharacteristics(pro);
    if (s->client || s->device) drop_device(s, s->floor);
    if (s->watching) s->all->lpVtbl->UnregisterEndpointNotificationCallback(s->all, &listener);
    LET_GO(s->all);
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}

// The thread that decodes and refills the ring can be starved even if the
// WASAPI thread runs on time. Register the former only while music plays.
uint64_t sm_feeder_begin(void) {
    DWORD index = 0;
    return (uintptr_t)AvSetMmThreadCharacteristicsW(L"Audio", &index);
}

void sm_feeder_end(uint64_t task) {
    if (task) AvRevertMmThreadCharacteristics((HANDLE)(uintptr_t)task);
}

void sm_speaker_raw(struct sm_speaker *s) { s->raw = true; }

int32_t sm_speaker_connect(struct sm_speaker *s) {
    s->wish = CreateEventW(NULL, FALSE, FALSE, NULL);
    s->room_there = CreateEventW(NULL, FALSE, FALSE, NULL);
    s->ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!s->wish || !s->room_there || !s->ready) return (int32_t)GetLastError();
    s->thread = CreateThread(NULL, 0, run, s, 0, NULL);
    if (!s->thread) return (int32_t)GetLastError();
    WaitForSingleObject(s->ready, INFINITE);
    return s->first_error;
}

void sm_speaker_free(struct sm_speaker *s) {
    if (!s) return;
    if (s->thread) {
        bool played = s->playing;
        s->playing = false;
        soon(s);
        // A fade, not a click, if it was playing.
        for (int i = 0; played && i < 6 && !s->quiet; i++) Sleep(10);
        s->closing = true;
        soon(s);
        WaitForSingleObject(s->thread, INFINITE);
        CloseHandle(s->thread);
    }
    if (s->wish) CloseHandle(s->wish);
    if (s->room_there) CloseHandle(s->room_there);
    if (s->ready) CloseHandle(s->ready);
    free(s->ring);
    _aligned_free(s);
}

// The speaker on Linux: lock-free ring buffer matching ../mac/speaker.c semantics,
// with a PipeWire (libpipewire-0.3) output stream for `sm_speaker_connect`.
#define _POSIX_C_SOURCE 200809L
#include "sound_linux.h"

#include <errno.h>
#include <math.h>
#include <pipewire/pipewire.h>
#include <pthread.h>
#include <spa/param/audio/format-utils.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define RATE 44100
#define FADE 441  // frames of a pause, a resume and a flush: 10 ms
#define SWEEP 882 // frames for the volume from 0 to 1: 20 ms
#define TAIL 220  // frames in which the last sample dies away when nothing follows it: 5 ms
#define MOMENTS 256
#define KEPT (3 * RATE) // frames kept behind those handed over, for going back to what was heard

#define APART _Alignas(128)

struct moment {
    _Atomic uint64_t stamp; // odd while it is being written
    _Atomic uint64_t first, count, at;
};

struct sm_speaker {
    float *ring;
    uint64_t mask;
    uint64_t room;

    // Caller's side.
    APART _Atomic uint64_t written;
    _Atomic uint64_t flushed;
    _Atomic uint64_t last;
    _Atomic bool playing;
    _Atomic float volume;
    _Atomic uint64_t floor;

    // Callback's side.
    APART _Atomic uint64_t read;
    _Atomic uint64_t moment_count;
    _Atomic uint64_t underruns, missing;
    _Atomic bool quiet;
    _Atomic bool inside;
    _Atomic uint64_t beats;
    float fade;
    float level;
    float before[2];
    float tail[2];
    uint32_t tail_left;
    bool starved;
    uint64_t dropped;
    struct moment moments[MOMENTS];

    // Backend / control side.
    APART _Atomic bool gate;
    _Atomic bool hold;
    _Atomic uint64_t forgotten;
    _Atomic bool closing, unplugged;
    _Atomic int32_t error;
    _Atomic uint64_t latency;

    // PipeWire handles (NULL/false for silent speakers).
    bool connected;
    struct pw_thread_loop *pw_loop;
    struct pw_context *pw_ctx;
    struct pw_core *pw_core;
    struct pw_stream *pw_stream;
    struct spa_hook stream_listener;
    _Atomic int pw_state;
};

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void sleep_us(long us) {
    struct timespec ts = { .tv_sec = 0, .tv_nsec = us * 1000L };
    nanosleep(&ts, NULL);
}

static pthread_once_t pw_init_once = PTHREAD_ONCE_INIT;
static void do_pw_init(void) { pw_init(NULL, NULL); }

// ---- The callback / DSP ----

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

static uint32_t play(struct sm_speaker *s, float *out, uint64_t from, uint32_t n, bool open) {
    float want = atomic_load_explicit(&s->volume, memory_order_relaxed);
    if (s->fade == 0) s->level = want;
    uint32_t i = 0;
    while (i < n) {
        if (open && s->fade == 1 && s->level == want) {
            uint64_t at = (from + i) & s->mask;
            uint64_t piece = s->mask + 1 - at < n - i ? s->mask + 1 - at : n - i;
            if (want == 1) memcpy(out + 2 * i, s->ring + 2 * at, piece * 8);
            else for (uint64_t k = 0; k < 2 * piece; k++) out[2 * i + k] = s->ring[2 * at + k] * want;
            i += (uint32_t)piece;
            continue;
        }
        if (!open && s->fade == 0) break;
        float gain = step_fade(s, open) * step_level(s, want);
        const float *in = s->ring + 2 * ((from + i) & s->mask);
        out[2 * i] = in[0] * gain;
        out[2 * i + 1] = in[1] * gain;
        i++;
    }
    return i;
}

static void add_tail(struct sm_speaker *s, float *out, uint32_t from, uint32_t to) {
    for (uint32_t i = from; i < to && s->tail_left; i++) {
        float gain = (float)--s->tail_left / TAIL;
        out[2 * i] += s->tail[0] * gain;
        out[2 * i + 1] += s->tail[1] * gain;
    }
}

static void break_off(struct sm_speaker *s, const float *out, uint32_t i) {
    if (s->fade == 0) return;
    s->tail[0] = i ? out[2 * i - 2] : s->before[0];
    s->tail[1] = i ? out[2 * i - 1] : s->before[1];
    s->tail_left = TAIL;
    s->fade = 0;
}

static void render(struct sm_speaker *s, float *out, uint32_t n, uint64_t at) {
    uint64_t read = atomic_load_explicit(&s->read, memory_order_relaxed);
    bool playing = atomic_load_explicit(&s->playing, memory_order_acquire) &&
                   !atomic_load_explicit(&s->hold, memory_order_acquire);
    uint64_t flushed = atomic_load_explicit(&s->flushed, memory_order_acquire);
    uint64_t written = atomic_load_explicit(&s->written, memory_order_acquire);

    uint32_t done = 0;
    bool dropping = flushed != s->dropped;
    if (dropping) {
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
        remember(s, read, k, at + (uint64_t)done * 1000000000ull / RATE);
        add_tail(s, out, done, done + k);
        if (k) s->starved = false;
        read += k;
        done += k;
        bool finished = atomic_load_explicit(&s->last, memory_order_relaxed) == written;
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

// ---- PipeWire callbacks ----

static void on_pw_state_changed(void *userdata, enum pw_stream_state old,
                                enum pw_stream_state state, const char *error) {
    (void)old;
    (void)error;
    struct sm_speaker *s = userdata;
    atomic_store_explicit(&s->pw_state, (int)state, memory_order_release);
    if (state == PW_STREAM_STATE_ERROR) {
        atomic_store_explicit(&s->error, EIO, memory_order_relaxed);
        atomic_store_explicit(&s->unplugged, true, memory_order_relaxed);
    }
    if (s->pw_loop) pw_thread_loop_signal(s->pw_loop, false);
}

static void on_pw_process(void *userdata) {
    struct sm_speaker *s = userdata;
    struct pw_buffer *b = pw_stream_dequeue_buffer(s->pw_stream);
    if (!b) return;
    struct spa_buffer *buf = b->buffer;
    float *dst = buf->datas[0].data;
    if (!dst) {
        pw_stream_queue_buffer(s->pw_stream, b);
        return;
    }

    const uint32_t stride = sizeof(float) * 2;
    uint32_t max_frames = buf->datas[0].maxsize / stride;
    uint32_t n_frames = max_frames;
    if (b->requested > 0 && b->requested < n_frames) n_frames = (uint32_t)b->requested;

    atomic_store(&s->inside, true);
    if (!atomic_load(&s->gate)) {
        atomic_store(&s->inside, false);
        memset(dst, 0, (size_t)n_frames * stride);
    } else {
        uint64_t at = now_ns();
        struct pw_time pwt;
        if (pw_stream_get_time_n(s->pw_stream, &pwt, sizeof pwt) == 0 && pwt.rate.denom > 0) {
            uint64_t delay_ns = (uint64_t)pwt.delay * 1000000000ull *
                                (uint64_t)pwt.rate.num / (uint64_t)pwt.rate.denom;
            atomic_store_explicit(&s->latency, delay_ns, memory_order_relaxed);
        }
        render(s, dst, n_frames, at);
        atomic_fetch_add_explicit(&s->beats, 1, memory_order_relaxed);
        atomic_store(&s->inside, false);
    }

    buf->datas[0].chunk->offset = 0;
    buf->datas[0].chunk->stride = (int32_t)stride;
    buf->datas[0].chunk->size = n_frames * stride;
    pw_stream_queue_buffer(s->pw_stream, b);
}

static const struct pw_stream_events pw_events = {
    PW_VERSION_STREAM_EVENTS,
    .state_changed = on_pw_state_changed,
    .process = on_pw_process,
};

// ---- Caller's side ----

struct sm_speaker *sm_speaker_new(uint64_t room) {
    uint64_t size = 1024;
    while (size < room + KEPT) size *= 2;
    size_t alloc_sz = (sizeof(struct sm_speaker) + 127) / 128 * 128;
    struct sm_speaker *s = aligned_alloc(128, alloc_sz);
    if (!s) return NULL;
    memset(s, 0, sizeof *s);
    s->ring = calloc((size_t)size, 8);
    if (!s->ring) {
        free(s);
        return NULL;
    }
    s->mask = size - 1;
    s->room = room;
    s->last = UINT64_MAX;
    s->volume = 1.0f;
    s->quiet = true;
    atomic_init(&s->pw_state, (int)PW_STREAM_STATE_UNCONNECTED);
    return s;
}

static void pw_teardown(struct sm_speaker *s) {
    if (!s->pw_loop) return;
    atomic_store(&s->gate, false);
    for (int i = 0; i < 200 && atomic_load(&s->inside); i++) sleep_us(500);

    pw_thread_loop_lock(s->pw_loop);
    if (s->pw_stream) {
        pw_stream_destroy(s->pw_stream);
        s->pw_stream = NULL;
    }
    if (s->pw_core) {
        pw_core_disconnect(s->pw_core);
        s->pw_core = NULL;
    }
    if (s->pw_ctx) {
        pw_context_destroy(s->pw_ctx);
        s->pw_ctx = NULL;
    }
    pw_thread_loop_unlock(s->pw_loop);

    pw_thread_loop_stop(s->pw_loop);
    pw_thread_loop_destroy(s->pw_loop);
    s->pw_loop = NULL;
    s->connected = false;
}

int32_t sm_speaker_connect(struct sm_speaker *s) {
    if (!s) return EINVAL;
    if (s->connected) return 0;

    pthread_once(&pw_init_once, do_pw_init);

    struct pw_thread_loop *loop = pw_thread_loop_new("blood-sound", NULL);
    if (!loop) {
        atomic_store_explicit(&s->error, ENOMEM, memory_order_relaxed);
        return ENOMEM;
    }

    struct pw_context *ctx = pw_context_new(pw_thread_loop_get_loop(loop), NULL, 0);
    if (!ctx) {
        int32_t err = errno ? errno : ENOENT;
        pw_thread_loop_destroy(loop);
        atomic_store_explicit(&s->error, err, memory_order_relaxed);
        return err;
    }

    errno = 0;
    struct pw_core *core = pw_context_connect(ctx, NULL, 0);
    if (!core) {
        int32_t err = errno ? errno : ECONNREFUSED;
        pw_context_destroy(ctx);
        pw_thread_loop_destroy(loop);
        atomic_store_explicit(&s->error, err, memory_order_relaxed);
        return err;
    }

    char group[64];
    snprintf(group, sizeof group, SM_GROUP, (int)getpid());
    struct pw_properties *props = pw_properties_new(
        PW_KEY_NODE_GROUP, group,
        PW_KEY_MEDIA_TYPE, "Audio",
        PW_KEY_MEDIA_CATEGORY, "Playback",
        PW_KEY_MEDIA_ROLE, "Music",
        NULL);
    struct pw_stream *stream = pw_stream_new(core, "bloodify", props);
    if (!stream) {
        pw_core_disconnect(core);
        pw_context_destroy(ctx);
        pw_thread_loop_destroy(loop);
        atomic_store_explicit(&s->error, ENOMEM, memory_order_relaxed);
        return ENOMEM;
    }

    s->pw_loop = loop;
    s->pw_ctx = ctx;
    s->pw_core = core;
    s->pw_stream = stream;
    atomic_store_explicit(&s->pw_state, (int)PW_STREAM_STATE_UNCONNECTED, memory_order_relaxed);
    pw_stream_add_listener(stream, &s->stream_listener, &pw_events, s);

    uint8_t pod_buf[1024];
    struct spa_pod_builder b = SPA_POD_BUILDER_INIT(pod_buf, sizeof pod_buf);
    const struct spa_pod *params[1];
    struct spa_audio_info_raw info = SPA_AUDIO_INFO_RAW_INIT(
        .format = SPA_AUDIO_FORMAT_F32,
        .rate = RATE,
        .channels = 2,
        .position = { SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR });
    params[0] = spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info);

    int res = pw_stream_connect(
        stream,
        PW_DIRECTION_OUTPUT,
        PW_ID_ANY,
        (enum pw_stream_flags)(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS),
        params, 1);
    if (res < 0) {
        int32_t err = -res;
        pw_teardown(s);
        atomic_store_explicit(&s->error, err, memory_order_relaxed);
        return err;
    }

    if (pw_thread_loop_start(loop) < 0) {
        pw_teardown(s);
        atomic_store_explicit(&s->error, EIO, memory_order_relaxed);
        return EIO;
    }

    // Wait briefly for PipeWire stream to leave UNCONNECTED/CONNECTING.
    pw_thread_loop_lock(loop);
    int st = atomic_load_explicit(&s->pw_state, memory_order_acquire);
    if (st == PW_STREAM_STATE_UNCONNECTED || st == PW_STREAM_STATE_CONNECTING) {
        (void)pw_thread_loop_timed_wait(loop, 1);
        st = atomic_load_explicit(&s->pw_state, memory_order_acquire);
    }
    pw_thread_loop_unlock(loop);

    if (st == PW_STREAM_STATE_ERROR || st == PW_STREAM_STATE_UNCONNECTED || st == PW_STREAM_STATE_CONNECTING) {
        int32_t err = atomic_load_explicit(&s->error, memory_order_relaxed);
        if (!err) err = ECONNREFUSED;
        pw_teardown(s);
        atomic_store_explicit(&s->error, err, memory_order_relaxed);
        return err;
    }

    atomic_store(&s->gate, true);
    s->connected = true;
    return 0;
}

uint64_t sm_speaker_write(struct sm_speaker *s, const float *in, size_t samples) {
    uint64_t written = atomic_load_explicit(&s->written, memory_order_relaxed);
    uint64_t used = written - atomic_load_explicit(&s->read, memory_order_acquire);
    uint64_t n = samples / 2;
    if (used >= s->room) return 0;
    if (n > s->room - used) n = s->room - used;
    uint64_t at = written & s->mask;
    uint64_t piece = s->mask + 1 - at < n ? s->mask + 1 - at : n;
    memcpy(s->ring + 2 * at, in, piece * 8);
    memcpy(s->ring, in + 2 * piece, (n - piece) * 8);
    atomic_store_explicit(&s->written, written + n, memory_order_release);
    return n;
}

void sm_speaker_play(struct sm_speaker *s, bool on) {
    if (on) {
        s->unplugged = false;
        s->error = 0;
    }
    s->playing = on;
}

void sm_speaker_flush(struct sm_speaker *s) {
    atomic_store_explicit(&s->flushed, atomic_load_explicit(&s->written, memory_order_relaxed), memory_order_release);
}

void sm_speaker_finish(struct sm_speaker *s) {
    s->last = atomic_load_explicit(&s->written, memory_order_relaxed);
}

void sm_speaker_volume(struct sm_speaker *s, float volume) {
    s->volume = volume > 1 ? 1 : volume > 0 ? volume : 0;
}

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
            uint64_t gone = (now - at) >= 10000000000ull ? frames : (now - at) * RATE / 1000000000ull;
            return first + (gone < frames ? gone : frames);
        }
        oldest = first;
    }
    return oldest;
}

static uint64_t heard_by(struct sm_speaker *s, uint64_t now) {
    uint64_t floor = atomic_load(&s->floor), at;
    do {
        at = sounding(s, now);
        if (at < floor) at = floor;
    } while (!atomic_compare_exchange_strong(&s->floor, &floor, at));
    return at;
}

void sm_speaker_state(struct sm_speaker *s, uint64_t now, struct sm_speaker_state *out) {
    uint64_t at = heard_by(s, now ? now : now_ns());
    uint64_t flushed = s->flushed;
    uint64_t read = s->read;
    uint64_t written = s->written;
    out->heard = at > flushed ? at - flushed : 0;
    out->queued = written - (read > flushed ? read : flushed);
    if (out->queued > s->mask + 1) out->queued = s->mask + 1;
    out->underruns = s->underruns;
    out->missing = s->missing;
    out->latency_ns = s->latency;
    out->error = s->error;
    out->playing = s->playing;
    out->unplugged = s->unplugged;
}

void sm_speaker_pull(struct sm_speaker *s, float *out, size_t samples, uint64_t at) {
    render(s, out, (uint32_t)(samples / 2), at);
}

static void go_back(struct sm_speaker *s, uint64_t heard) {
    uint64_t read = s->read, most = s->mask + 1 - s->room;
    if (heard + most < read) heard = read - most;
    if (heard > read) heard = read;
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

void sm_speaker_free(struct sm_speaker *s) {
    if (!s) return;
    if (s->connected) {
        s->playing = false;
        for (int i = 0; i < 6 && s->gate && !s->quiet; i++) sleep_us(10000);
        s->closing = true;
        pw_teardown(s);
    }
    free(s->ring);
    free(s);
}

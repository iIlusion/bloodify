// The sound of one other process and those below it, for Spotify's Soloist: PipeWire is asked to play it into a sink of
// ours instead of the speaker, which both mutes it and brings it here as stereo f32 at 44.1 kHz.
//
// That is the same wish a volume control makes when a person moves a program to another output (`target.object`, which the
// session manager follows). When the tap closes, the wish is taken back and the process is heard by itself again; so it is,
// too, if we are gone: a sink that isn't there counts for nothing.
//
// All but reading happens on PipeWire's own thread. Nothing runs before `sm_tap_new`, and nothing at all for a pid of 0.
#define _POSIX_C_SOURCE 200809L
#include "sound_linux.h"

#include <errno.h>
#include <pipewire/extensions/metadata.h>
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
#define RING (1u << 16) // frames, a power of two: more than a second
#define MOST 64
#define MS 1000000ull // in ns

struct client { uint32_t id; int32_t pid; };
struct node {
    uint32_t id, client;
    bool ours;       // it plays into our sink, as far as we have asked
    uint32_t again;  // how often somebody else moved it since
    char before[64]; // where it was to play before, "" for nowhere in particular
};

struct sm_tap {
    int32_t pid;
    bool mute;
    float *ring;
    uint64_t made;
    _Atomic uint64_t opened;
    _Atomic int32_t error;
    // PipeWire's thread's: `sounded` is the time of the last sample that wasn't 0.
    _Alignas(128) _Atomic uint64_t written, sounded;
    // The reader's.
    _Alignas(128) _Atomic uint64_t read;

    struct pw_thread_loop *loop;
    struct pw_context *context;
    struct pw_core *core;
    struct pw_registry *registry;
    struct pw_metadata *wishes;
    struct pw_stream *stream;
    struct spa_hook on_core, on_registry, on_wishes, on_stream;
    int synced;
    bool ready; // the sink is there
    char serial[32];
    struct client clients[MOST];
    struct node nodes[MOST];
    uint32_t many_clients, many_nodes;
};

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void sm_tap_put(struct sm_tap *t, const float *in, size_t samples) {
    uint64_t n = samples / 2, written = atomic_load_explicit(&t->written, memory_order_relaxed);
    // Before the ring is asked for room: whether there is sound must be known when nobody reads, too.
    for (uint64_t i = 0; i < 2 * n; i++)
        if (in[i] != 0) { atomic_store_explicit(&t->sounded, now_ns(), memory_order_relaxed); break; }
    uint64_t room = RING - (written - atomic_load_explicit(&t->read, memory_order_acquire));
    if (n > room) n = room; // nobody reads: what comes too late is lost
    uint64_t slot = written % RING, piece = RING - slot < n ? RING - slot : n;
    memcpy(t->ring + 2 * slot, in, piece * 8);
    memcpy(t->ring, in + 2 * piece, (n - piece) * 8);
    atomic_store_explicit(&t->written, written + n, memory_order_release);
}

// ---- which nodes are the process's

static int32_t parent_of(int32_t pid) {
    char path[64], line[512];
    snprintf(path, sizeof path, "/proc/%d/stat", pid);
    FILE *f = fopen(path, "re");
    if (!f) return 0;
    size_t n = fread(line, 1, sizeof line - 1, f);
    fclose(f);
    line[n] = 0;
    // The name before it may hold anything, brackets too.
    const char *p = strrchr(line, ')');
    int parent = 0;
    return p && sscanf(p + 1, " %*c %d", &parent) == 1 ? parent : 0;
}
static bool is_ours(const struct sm_tap *t, int32_t pid) {
    for (int i = 0; i < 5 && pid > 1; i++, pid = parent_of(pid)) if (pid == t->pid) return true;
    return false;
}

static void wish(struct sm_tap *t, struct node *n, const char *serial) {
    pw_metadata_set_property(t->wishes, n->id, "target.object", serial && *serial ? "Spa:Id" : NULL, serial && *serial ? serial : NULL);
}

// Moves what is there and not moved yet, once all three are known: the node, whose it is, and our sink.
static void look(struct sm_tap *t) {
    bool any = false;
    if (t->mute && t->wishes && t->ready && t->serial[0]) {
        for (uint32_t i = 0; i < t->many_nodes; i++) {
            struct node *n = &t->nodes[i];
            for (uint32_t k = 0; k < t->many_clients && !n->ours; k++) {
                if (t->clients[k].id != n->client || !is_ours(t, t->clients[k].pid)) continue;
                n->ours = true;
                wish(t, n, t->serial);
            }
            any = any || n->ours;
        }
    }
    // Without `mute` it is only asked whether all of this can be had.
    if (!t->mute) any = t->ready && t->wishes;
    if (!any) t->opened = 0; else if (!t->opened) t->opened = now_ns();
}

static void on_global(void *data, uint32_t id, uint32_t permissions, const char *type, uint32_t version, const struct spa_dict *props) {
    (void)permissions; (void)version;
    struct sm_tap *t = data;
    const char *s;
    if (!props) return;
    if (!strcmp(type, PW_TYPE_INTERFACE_Client)) {
        if ((s = spa_dict_lookup(props, PW_KEY_SEC_PID)) && t->many_clients < MOST && is_ours(t, atoi(s))) t->clients[t->many_clients++] = (struct client){id, atoi(s)};
    } else if (!strcmp(type, PW_TYPE_INTERFACE_Node)) {
        if (t->stream && id == pw_stream_get_node_id(t->stream) && (s = spa_dict_lookup(props, PW_KEY_OBJECT_SERIAL))) snprintf(t->serial, sizeof t->serial, "%s", s);
        const char *kind = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS), *client = spa_dict_lookup(props, PW_KEY_CLIENT_ID);
        if (kind && client && !strcmp(kind, "Stream/Output/Audio") && t->many_nodes < MOST) t->nodes[t->many_nodes++] = (struct node){.id = id, .client = (uint32_t)atoi(client)};
    } else return;
    look(t);
}
static void on_global_remove(void *data, uint32_t id) {
    struct sm_tap *t = data;
    for (uint32_t i = 0; i < t->many_clients; i++) if (t->clients[i].id == id) { t->clients[i] = t->clients[--t->many_clients]; break; }
    for (uint32_t i = 0; i < t->many_nodes; i++) if (t->nodes[i].id == id) { t->nodes[i] = t->nodes[--t->many_nodes]; break; }
    look(t);
}

// Programs such as EasyEffects move every new stream to a sink of their own: ours goes there afterwards, from our speaker.
static int on_wish(void *data, uint32_t subject, const char *key, const char *type, const char *value) {
    (void)type;
    struct sm_tap *t = data;
    if (!key || strcmp(key, "target.object")) return 0;
    for (uint32_t i = 0; i < t->many_nodes; i++) {
        struct node *n = &t->nodes[i];
        if (n->id != subject || (value && !strcmp(value, t->serial))) continue;
        snprintf(n->before, sizeof n->before, "%s", value ? value : "");
        if (n->ours && n->again++ < 10) wish(t, n, t->serial);
    }
    return 0;
}
static const struct pw_metadata_events wish_events = {PW_VERSION_METADATA_EVENTS, .property = on_wish};

// What each node was told before comes right after the wishes are bound, and before ours: `on_wish` keeps it.
static void on_any_global(void *data, uint32_t id, uint32_t permissions, const char *type, uint32_t version, const struct spa_dict *props) {
    struct sm_tap *t = data;
    const char *name = props ? spa_dict_lookup(props, PW_KEY_METADATA_NAME) : NULL;
    if (!t->wishes && !strcmp(type, PW_TYPE_INTERFACE_Metadata) && name && !strcmp(name, "default")) {
        t->wishes = pw_registry_bind(t->registry, id, type, PW_VERSION_METADATA, 0);
        if (t->wishes) pw_metadata_add_listener(t->wishes, &t->on_wishes, &wish_events, t);
        return;
    }
    on_global(data, id, permissions, type, version, props);
}
static const struct pw_registry_events registry_events = {PW_VERSION_REGISTRY_EVENTS, .global = on_any_global, .global_remove = on_global_remove};

static void on_done(void *data, uint32_t id, int seq) {
    struct sm_tap *t = data;
    if (id == PW_ID_CORE && seq == t->synced) { t->synced = 0; pw_thread_loop_signal(t->loop, false); }
}
static void on_core_error(void *data, uint32_t id, int seq, int res, const char *message) {
    (void)seq; (void)message;
    struct sm_tap *t = data;
    // A node that is gone already is no error of ours.
    if (id != PW_ID_CORE || res != -EPIPE) return;
    t->error = EPIPE;
    t->opened = 0;
    pw_thread_loop_signal(t->loop, false);
}
static const struct pw_core_events core_events = {PW_VERSION_CORE_EVENTS, .done = on_done, .error = on_core_error};
// Until PipeWire has done all it was asked, half a second at most.
static void sync_up(struct sm_tap *t) {
    struct timespec until;
    pw_thread_loop_get_time(t->loop, &until, 500 * MS);
    t->synced = pw_core_sync(t->core, PW_ID_CORE, 0);
    while (t->synced && !t->error) if (pw_thread_loop_timed_wait_full(t->loop, &until) < 0) break;
}

static void on_state(void *data, enum pw_stream_state old, enum pw_stream_state state, const char *error) {
    (void)old; (void)error;
    struct sm_tap *t = data;
    t->ready = state == PW_STREAM_STATE_PAUSED || state == PW_STREAM_STATE_STREAMING;
    if (state == PW_STREAM_STATE_ERROR) t->error = EIO;
    look(t);
}
static void on_process(void *data) {
    struct sm_tap *t = data;
    struct pw_buffer *b = pw_stream_dequeue_buffer(t->stream);
    if (!b) return;
    struct spa_data *d = &b->buffer->datas[0];
    if (d->data && d->chunk->offset < d->maxsize) {
        uint32_t size = d->chunk->size < d->maxsize - d->chunk->offset ? d->chunk->size : d->maxsize - d->chunk->offset;
        sm_tap_put(t, (const float *)((const uint8_t *)d->data + d->chunk->offset), size / 4);
    }
    pw_stream_queue_buffer(t->stream, b);
}
static const struct pw_stream_events stream_events = {PW_VERSION_STREAM_EVENTS, .state_changed = on_state, .process = on_process};

static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static void begin(void) { pw_init(NULL, NULL); }

static int32_t open_all(struct sm_tap *t) {
    pthread_once(&g_once, begin);
    if (!(t->loop = pw_thread_loop_new("bloodify.tap", NULL))) return ENOMEM;
    if (!(t->context = pw_context_new(pw_thread_loop_get_loop(t->loop), NULL, 0))) return ENOMEM;
    if (!(t->core = pw_context_connect(t->context, NULL, 0))) return errno ? errno : ECONNREFUSED;
    pw_core_add_listener(t->core, &t->on_core, &core_events, t);

    char name[64], group[64];
    snprintf(name, sizeof name, "bloodify.tap.%d", (int)getpid());
    snprintf(group, sizeof group, SM_GROUP, (int)getpid());
    struct pw_properties *p = pw_properties_new(PW_KEY_MEDIA_CLASS, "Audio/Sink", PW_KEY_NODE_NAME, name, PW_KEY_NODE_DESCRIPTION, "Bloodify (Spotify Soloist)",
        PW_KEY_NODE_VIRTUAL, "true", PW_KEY_NODE_GROUP, group,
        // Never the one that new programs play on.
        PW_KEY_PRIORITY_SESSION, "0", PW_KEY_PRIORITY_DRIVER, "0", NULL);
    if (!(t->stream = pw_stream_new(t->core, name, p))) return ENOMEM;
    pw_stream_add_listener(t->stream, &t->on_stream, &stream_events, t);
    uint8_t room[1024];
    struct spa_pod_builder b = SPA_POD_BUILDER_INIT(room, sizeof room);
    struct spa_audio_info_raw info = SPA_AUDIO_INFO_RAW_INIT(.format = SPA_AUDIO_FORMAT_F32, .rate = RATE, .channels = 2, .position = {SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR});
    const struct spa_pod *params[1] = {spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info)};
    int e = pw_stream_connect(t->stream, PW_DIRECTION_INPUT, PW_ID_ANY, PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS, params, 1);
    if (e < 0) return -e;
    if (!(t->registry = pw_core_get_registry(t->core, PW_VERSION_REGISTRY, 0))) return ENOMEM;
    pw_registry_add_listener(t->registry, &t->on_registry, &registry_events, t);
    return pw_thread_loop_start(t->loop) < 0 ? EIO : 0;
}

struct sm_tap *sm_tap_new(int32_t pid, bool mute) {
    struct sm_tap *t = aligned_alloc(128, (sizeof *t + 127) / 128 * 128);
    if (!t) return NULL;
    memset(t, 0, sizeof *t);
    t->pid = pid;
    t->mute = mute;
    t->made = now_ns();
    if (!(t->ring = calloc(RING, 8))) { free(t); return NULL; }
    if (pid > 0) {
        int32_t e = open_all(t);
        if (e) t->error = e;
    }
    return t;
}

void sm_tap_free(struct sm_tap *t) {
    if (!t) return;
    if (t->loop) {
        pw_thread_loop_lock(t->loop);
        if (t->wishes && !t->error) {
            for (uint32_t i = 0; i < t->many_nodes; i++) {
                if (!t->nodes[i].ours) continue;
                t->nodes[i].ours = false;
                wish(t, &t->nodes[i], t->nodes[i].before);
            }
            sync_up(t);
        }
        if (t->stream) pw_stream_destroy(t->stream);
        t->stream = NULL;
        if (t->wishes) pw_proxy_destroy((struct pw_proxy *)t->wishes);
        if (t->registry) pw_proxy_destroy((struct pw_proxy *)t->registry);
        if (t->core) pw_core_disconnect(t->core);
        if (t->context) pw_context_destroy(t->context);
        pw_thread_loop_unlock(t->loop);
        pw_thread_loop_stop(t->loop);
        pw_thread_loop_destroy(t->loop);
    }
    free(t->ring);
    free(t);
}

uint64_t sm_tap_read(struct sm_tap *t, float *out, size_t samples) {
    uint64_t read = atomic_load_explicit(&t->read, memory_order_relaxed), n = atomic_load_explicit(&t->written, memory_order_acquire) - read;
    if (n > samples / 2) n = samples / 2;
    uint64_t slot = read % RING, piece = RING - slot < n ? RING - slot : n;
    memcpy(out, t->ring + 2 * slot, piece * 8);
    memcpy(out + 2 * piece, t->ring, (n - piece) * 8);
    atomic_store_explicit(&t->read, read + n, memory_order_release);
    return n;
}

void sm_tap_state(struct sm_tap *t, struct sm_tap_state *out) {
    uint64_t now = now_ns(), sounded = t->sounded, opened = t->opened, read = t->read, written = t->written;
    out->waiting = written - read;
    out->quiet_ms = !sounded ? UINT64_MAX : now > sounded ? (now - sounded) / MS : 0;
    out->error = t->error;
    out->open = opened != 0;
    // What failed won't open any more: it counts from its beginning, so that who waits gives up.
    if (!opened && out->error) opened = t->made;
    out->open_ms = opened && now > opened ? (now - opened) / MS : 0;
}

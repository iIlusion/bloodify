// Linux platform implementation of the `bl_*` hooks declared in `app/bloodify/mac/mac.blood`.
// Mirrors `app/bloodify/mac/bloodify.m` with honest fallbacks for features that depend on macOS
// or a live desktop environment (Wayland/X11, D-Bus MPRIS, Metal/IOSurface).
#define _GNU_SOURCE

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <fontconfig/fontconfig.h>
#include <gio/gio.h>
#include <glib.h>

#ifdef __GLIBC__
#include <malloc.h>
#endif

// Exported by `pkg/ui`'s `linux/shell_linux.c` (real or headless stub).
extern uint64_t blood_ui_post_event(uint64_t host, uint64_t kind, uint64_t mods, int64_t a, int64_t b);
extern uint64_t blood_ui_toggle_fullscreen(uint64_t host);

// ---- wake / host / visibility / test globals

static _Atomic uint64_t g_host = 0;
static _Atomic bool g_visible = true;
static _Atomic bool g_pending = false;

static void (*_Atomic g_hook)(void) = NULL;
void bl_hook(void (*f)(void)) { atomic_store(&g_hook, f); }

// One wake at a time is enough: the window looks at everything when it comes round.
void bl_wake(void) {
    void (*f)(void) = atomic_load(&g_hook);
    if (f) f();
    uint64_t h = atomic_load(&g_host);
    if (h && !atomic_exchange(&g_pending, true)) {
        (void)blood_ui_post_event(h, 0x5001, 0, 0, 0);
    }
}

void bl_awake(void) { atomic_store(&g_pending, false); }
void bl_host(uint64_t host) { atomic_store(&g_host, host); }

// For tests with a window that lies where nobody sees it: it counts as seen while it is open.
int32_t bl_testing = 0;
int32_t bl_visible(void) { return atomic_load(&g_visible) || (bl_testing == 1); }

// ---- event & folder-path queues

typedef struct {
    int32_t what;
    double value;
} Said;

// Beside the numbers in `mac.blood`: these three are for the window itself.
#define TRAY_TOGGLE 44
#define TRAY_SHOW 45
#define TRAY_QUIT 46

#define SAID_CAP 64
#define PATH_CAP 64

static pthread_mutex_t g_queue_mu = PTHREAD_MUTEX_INITIALIZER;
static Said g_said[SAID_CAP];
static uint32_t g_head = 0, g_tail = 0;

static char *g_paths[PATH_CAP];
static uint32_t g_path_head = 0, g_path_tail = 0;

static void say(int32_t what, double value) {
    pthread_mutex_lock(&g_queue_mu);
    if (g_tail - g_head < SAID_CAP) {
        g_said[g_tail++ % SAID_CAP] = (Said){ what, value };
    }
    pthread_mutex_unlock(&g_queue_mu);
    bl_wake();
}

static bool push_path(const char *path) {
    char *copy = strdup(path);
    if (!copy) return false;
    bool ok = false;
    pthread_mutex_lock(&g_queue_mu);
    if (g_path_tail - g_path_head < PATH_CAP) {
        g_paths[g_path_tail++ % PATH_CAP] = copy;
        ok = true;
    }
    pthread_mutex_unlock(&g_queue_mu);
    if (!ok) free(copy);
    return ok;
}

int32_t bl_next(double *value) {
    int32_t what = 0;
    double v = 0.0;
    pthread_mutex_lock(&g_queue_mu);
    if (g_head != g_tail) {
        Said s = g_said[g_head++ % SAID_CAP];
        what = s.what;
        v = s.value;
    }
    pthread_mutex_unlock(&g_queue_mu);
    if (value && what != 0) *value = v;
    return what;
}

uint64_t bl_path(uint8_t *out, uint64_t room) {
    char *p = NULL;
    pthread_mutex_lock(&g_queue_mu);
    if (g_path_head != g_path_tail) {
        p = g_paths[g_path_head++ % PATH_CAP];
    }
    pthread_mutex_unlock(&g_queue_mu);
    if (!p) return 0;
    uint64_t n = (uint64_t)strlen(p);
    if (!out || n > room) {
        free(p);
        return 0;
    }
    memcpy(out, p, (size_t)n);
    free(p);
    return n;
}

// ---- small helpers: env, PATH lookup, safe fork/exec (never shell)

static bool env_nonempty(const char *name) {
    const char *v = getenv(name);
    return v != NULL && v[0] != '\0';
}

static bool has_wayland(void) { return env_nonempty("WAYLAND_DISPLAY"); }
static bool has_x11(void) { return env_nonempty("DISPLAY"); }
static bool has_display(void) { return has_wayland() || has_x11(); }

static bool is_executable_file(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return false;
    return access(path, X_OK) == 0;
}

static bool is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool find_in_path(const char *name) {
    if (!name || !name[0]) return false;
    if (strchr(name, '/')) return is_executable_file(name);
    const char *path = getenv("PATH");
    if (!path || !path[0]) return false;
    size_t nlen = strlen(name);
    const char *p = path;
    while (*p) {
        const char *sep = strchr(p, ':');
        size_t dlen = sep ? (size_t)(sep - p) : strlen(p);
        if (dlen == 0) {
            if (is_executable_file(name)) return true;
        } else if (dlen + 1 + nlen + 1 <= PATH_MAX) {
            char cand[PATH_MAX];
            memcpy(cand, p, dlen);
            cand[dlen] = '/';
            memcpy(cand + dlen + 1, name, nlen + 1);
            if (is_executable_file(cand)) return true;
        }
        if (!sep) break;
        p = sep + 1;
    }
    return false;
}

static void redirect_to_devnull(int fd) {
    int dn = open("/dev/null", fd == STDIN_FILENO ? O_RDONLY : O_WRONLY);
    if (dn >= 0) {
        if (dn != fd) {
            (void)dup2(dn, fd);
            close(dn);
        }
    }
}

static void reap_pid(pid_t pid) {
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
}

// Double-fork detached exec so children never block the UI thread and never become zombies.
static bool spawn_detached(char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        (void)setsid();
        redirect_to_devnull(STDIN_FILENO);
        redirect_to_devnull(STDOUT_FILENO);
        redirect_to_devnull(STDERR_FILENO);
        pid_t grand = fork();
        if (grand == 0) {
            execvp(argv[0], argv);
            _exit(127);
        }
        _exit(grand < 0 ? 1 : 0);
    }
    reap_pid(pid);
    return true;
}

// Writes `len` bytes to `fd`, shielding the calling thread from SIGPIPE without touching
// process-wide signal dispositions.
static void write_all_nosigpipe(int fd, const uint8_t *data, uint64_t len) {
    sigset_t pipe_set, old_set;
    sigemptyset(&pipe_set);
    sigaddset(&pipe_set, SIGPIPE);
    bool masked = pthread_sigmask(SIG_BLOCK, &pipe_set, &old_set) == 0;
    bool already_pending = false;
    if (masked) {
        sigset_t pend;
        sigemptyset(&pend);
        if (sigpending(&pend) == 0 && sigismember(&pend, SIGPIPE)) {
            already_pending = true;
        }
    }

    uint64_t off = 0;
    while (off < len) {
        size_t chunk = (len - off > 65536) ? 65536 : (size_t)(len - off);
        ssize_t w = write(fd, data + off, chunk);
        if (w > 0) {
            off += (uint64_t)w;
        } else if (w < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }

    if (masked) {
        if (!already_pending) {
            struct timespec zero = { 0, 0 };
            (void)sigtimedwait(&pipe_set, NULL, &zero);
        }
        (void)pthread_sigmask(SIG_SETMASK, &old_set, NULL);
    }
}

// Runs a clipboard writer via double-fork so tools like `wl-copy`/`xclip`/`xsel` can
// take ownership of the selection without blocking or leaving zombies.
static bool run_write_stdin(char *const argv[], const uint8_t *data, uint64_t len) {
    int pfd[2];
    if (pipe2(pfd, O_CLOEXEC) != 0) return false;
    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return false;
    }
    if (pid == 0) {
        close(pfd[1]);
        (void)setsid();
        if (pfd[0] != STDIN_FILENO) {
            (void)dup2(pfd[0], STDIN_FILENO);
            close(pfd[0]);
        }
        redirect_to_devnull(STDOUT_FILENO);
        redirect_to_devnull(STDERR_FILENO);
        pid_t grand = fork();
        if (grand == 0) {
            execvp(argv[0], argv);
            _exit(127);
        }
        _exit(grand < 0 ? 1 : 0);
    }
    close(pfd[0]);
    if (data && len > 0) write_all_nosigpipe(pfd[1], data, len);
    close(pfd[1]);
    reap_pid(pid);
    return true;
}

static bool run_read_stdout(char *const argv[], char *buf, size_t cap, size_t *out_len) {
    if (!buf || cap == 0 || !out_len) return false;
    *out_len = 0;
    int pfd[2];
    if (pipe2(pfd, O_CLOEXEC) != 0) return false;
    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return false;
    }
    if (pid == 0) {
        close(pfd[0]);
        redirect_to_devnull(STDIN_FILENO);
        if (pfd[1] != STDOUT_FILENO) {
            (void)dup2(pfd[1], STDOUT_FILENO);
            close(pfd[1]);
        }
        redirect_to_devnull(STDERR_FILENO);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(pfd[1]);
    size_t got = 0;
    while (got + 1 < cap) {
        ssize_t r = read(pfd[0], buf + got, cap - 1 - got);
        if (r > 0) {
            got += (size_t)r;
        } else if (r < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    close(pfd[0]);
    buf[got] = '\0';
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) return false;
    *out_len = got;
    return true;
}

// ---- window lifecycle & platform hooks

void bl_before(void) {}
int32_t bl_follow(void) { return 0; }
int32_t bl_live(void) { return 0; }

void bl_size(double *w, double *h) {
    if (w) *w = 0.0;
    if (h) *h = 0.0;
}

static void mpris_start(void);

int32_t bl_setup(uint64_t host) {
    atomic_store(&g_host, host);
    mpris_start();
    return 1;
}

// Single-instance lockfile via flock(LOCK_EX | LOCK_NB).
// Held open for the process lifetime; released automatically by the kernel on exit.
static int g_lock_fd = -1;
static pid_t g_lock_pid = -1;
static pthread_mutex_t g_lock_mu = PTHREAD_MUTEX_INITIALIZER;

// Another Bloodify runs already, perhaps with its window put away: that one comes to the front.
static void raise_other(void) {
    GDBusConnection *conn = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (!conn) return;
    GVariant *v = g_dbus_connection_call_sync(conn, "org.mpris.MediaPlayer2.bloodify", "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2", "Raise", NULL, NULL, G_DBUS_CALL_FLAGS_NO_AUTO_START, 1000, NULL, NULL);
    if (v) g_variant_unref(v);
    g_object_unref(conn);
}

int32_t bl_alone(void) {
    pid_t self = getpid();
    pthread_mutex_lock(&g_lock_mu);
    if (g_lock_fd >= 0 && g_lock_pid == self) {
        pthread_mutex_unlock(&g_lock_mu);
        return 1;
    }
    char path[PATH_MAX];
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    int written = 0;
    if (runtime && runtime[0] == '/' && is_dir(runtime)) {
        written = snprintf(path, sizeof(path), "%s/bloodify.lock", runtime);
    } else {
        written = snprintf(path, sizeof(path), "/tmp/bloodify-%lu.lock", (unsigned long)geteuid());
    }
    if (written <= 0 || (size_t)written >= sizeof(path)) {
        pthread_mutex_unlock(&g_lock_mu);
        return 1;
    }
    int fd = open(path, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0) {
        pthread_mutex_unlock(&g_lock_mu);
        return 1;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        int err = errno;
        close(fd);
        pthread_mutex_unlock(&g_lock_mu);
        if (err == EWOULDBLOCK || err == EAGAIN) {
            raise_other();
            return 0;
        }
        return 1;
    }
    g_lock_fd = fd;
    g_lock_pid = self;
    pthread_mutex_unlock(&g_lock_mu);
    return 1;
}

void bl_lights(int32_t on) { (void)on; }
void bl_drag(int32_t twice) { (void)twice; }
void bl_fullscreen(void) {
    uint64_t h = atomic_load(&g_host);
    if (h) (void)blood_ui_toggle_fullscreen(h);
}
void bl_hide_pointer(void) {}

void bl_front(void) {
    if (bl_testing) bl_testing = 1;
    say(TRAY_SHOW, 0.0);
}

int32_t bl_still(void) { return 0; }
void bl_busy(int32_t on) { (void)on; }

// On Linux, MPRIS2 `PropertiesChanged` is emitted from `bl_now`.
void bl_playing(void) {}

void bl_line(int32_t what, double at, double total, double wake, double zoom, const uint8_t *font, uint64_t n) {
    (void)what; (void)at; (void)total; (void)wake; (void)zoom; (void)font; (void)n;
}

// -1.0 keeps the bottom transport bar visible on Linux.
double bl_test_up = -1.0;
double bl_pointer_up(void) {
    if (bl_testing) return bl_test_up;
    return -1.0;
}

// ---- clipboard & Soloist key watching

void bl_copy(const uint8_t *s, uint64_t n) {
    if (!s && n > 0) return;
    if (has_wayland() && find_in_path("wl-copy")) {
        char *argv[] = { "wl-copy", NULL };
        (void)run_write_stdin(argv, s, n);
    } else if (has_x11() && find_in_path("xclip")) {
        char *argv[] = { "xclip", "-selection", "clipboard", NULL };
        (void)run_write_stdin(argv, s, n);
    } else if (has_x11() && find_in_path("xsel")) {
        char *argv[] = { "xsel", "--clipboard", "--input", NULL };
        (void)run_write_stdin(argv, s, n);
    }
}

static bool read_clipboard(char *buf, size_t cap, size_t *out_len) {
    if (has_wayland() && find_in_path("wl-paste")) {
        char *argv[] = { "wl-paste", "--no-newline", NULL };
        return run_read_stdout(argv, buf, cap, out_len);
    }
    if (has_x11() && find_in_path("xclip")) {
        char *argv[] = { "xclip", "-selection", "clipboard", "-o", NULL };
        return run_read_stdout(argv, buf, cap, out_len);
    }
    if (has_x11() && find_in_path("xsel")) {
        char *argv[] = { "xsel", "--clipboard", "--output", NULL };
        return run_read_stdout(argv, buf, cap, out_len);
    }
    return false;
}

static uint64_t fnv1a_64(const char *s, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint64_t)(unsigned char)s[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static bool is_spak_char(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '.' || c == '~' || c == '+' || c == '/' || c == '=' || c == '-';
}

// Matches `^spak_[A-Za-z0-9_.~+/=-]{12,400}$` from `bloodify.m`.
static bool is_valid_spak(const char *s, size_t len) {
    if (len < 5 + 12 || len > 5 + 400) return false;
    if (memcmp(s, "spak_", 5) != 0) return false;
    for (size_t i = 5; i < len; i++) {
        if (!is_spak_char((unsigned char)s[i])) return false;
    }
    return true;
}

static pthread_mutex_t g_key_mu = PTHREAD_MUTEX_INITIALIZER;
static bool g_key_watching = false;
static uint64_t g_key_hash = 0;
static size_t g_key_len = 0;

void bl_key_watch(void) {
    char buf[1024];
    size_t len = 0;
    if (!read_clipboard(buf, sizeof(buf), &len)) {
        pthread_mutex_lock(&g_key_mu);
        g_key_watching = false;
        g_key_hash = 0;
        g_key_len = 0;
        pthread_mutex_unlock(&g_key_mu);
        return;
    }
    pthread_mutex_lock(&g_key_mu);
    g_key_watching = true;
    g_key_hash = fnv1a_64(buf, len);
    g_key_len = len;
    pthread_mutex_unlock(&g_key_mu);
}

uint64_t bl_key_copied(uint8_t *out, uint64_t n) {
    if (!out || n == 0) return 0;
    pthread_mutex_lock(&g_key_mu);
    bool watching = g_key_watching;
    uint64_t prev_hash = g_key_hash;
    size_t prev_len = g_key_len;
    pthread_mutex_unlock(&g_key_mu);
    if (!watching) return 0;

    char buf[1024];
    size_t len = 0;
    if (!read_clipboard(buf, sizeof(buf), &len)) return 0;

    uint64_t hash = fnv1a_64(buf, len);
    if (len == prev_len && hash == prev_hash) return 0;

    pthread_mutex_lock(&g_key_mu);
    g_key_hash = hash;
    g_key_len = len;
    pthread_mutex_unlock(&g_key_mu);

    size_t start = 0;
    while (start < len && isspace((unsigned char)buf[start])) start++;
    size_t end = len;
    while (end > start && isspace((unsigned char)buf[end - 1])) end--;
    size_t tlen = end - start;
    if (!is_valid_spak(buf + start, tlen) || tlen > n) return 0;
    memcpy(out, buf + start, tlen);
    return (uint64_t)tlen;
}

// ---- folder picker (best-effort zenity / kdialog on a background thread)

static _Atomic bool g_folder_busy = false;

static void *folder_thread(void *arg) {
    (void)arg;
    char buf[PATH_MAX];
    size_t len = 0;
    bool ok = false;
    if (find_in_path("zenity")) {
        char *argv[] = { "zenity", "--file-selection", "--directory", "--title=Choose folders with songs", NULL };
        ok = run_read_stdout(argv, buf, sizeof(buf), &len);
    } else if (find_in_path("kdialog")) {
        const char *home = getenv("HOME");
        if (!home || !home[0]) home = "/";
        char *argv[] = { "kdialog", "--getexistingdirectory", (char *)home, "--title", "Choose folders with songs", NULL };
        ok = run_read_stdout(argv, buf, sizeof(buf), &len);
    }
    if (ok) {
        while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) buf[--len] = '\0';
        if (len > 0 && push_path(buf)) say(40, 0.0);
    }
    atomic_store(&g_folder_busy, false);
    return NULL;
}

void bl_folder(void) {
    if (!has_display()) return;
    if (!find_in_path("zenity") && !find_in_path("kdialog")) return;
    if (atomic_exchange(&g_folder_busy, true)) return;
    pthread_t th;
    if (pthread_create(&th, NULL, folder_thread, NULL) == 0) {
        pthread_detach(th);
    } else {
        atomic_store(&g_folder_busy, false);
    }
}

// ---- browse & reveal via xdg-open (no shell, strict URL validation)

static bool is_valid_http_url(const char *s, size_t len) {
    size_t scheme_len = 0;
    if (len > 7 && strncmp(s, "http://", 7) == 0) {
        scheme_len = 7;
    } else if (len > 8 && strncmp(s, "https://", 8) == 0) {
        scheme_len = 8;
    } else {
        return false;
    }
    if (len <= scheme_len || len >= 4096) return false;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7f) return false;
    }
    return true;
}

void bl_browse(const uint8_t *s, uint64_t n) {
    if (!s || n == 0 || n >= 4096) return;
    if (!has_display() || !find_in_path("xdg-open")) return;
    char url[4096];
    memcpy(url, s, (size_t)n);
    url[n] = '\0';
    if (!is_valid_http_url(url, (size_t)n)) return;
    char *argv[] = { "xdg-open", url, NULL };
    (void)spawn_detached(argv);
}

void bl_reveal(const uint8_t *s, uint64_t n) {
    if (!s || n == 0 || n >= PATH_MAX) return;
    if (!has_display() || !find_in_path("xdg-open")) return;
    char path[PATH_MAX];
    for (uint64_t i = 0; i < n; i++) {
        unsigned char c = s[i];
        if (c < 0x20 || c == 0x7f) return;
    }
    memcpy(path, s, (size_t)n);
    path[n] = '\0';
    if (path[0] == '-') return;

    struct stat st;
    if (stat(path, &st) == 0 && !S_ISDIR(st.st_mode)) {
        char *slash = strrchr(path, '/');
        if (slash == path) {
            path[1] = '\0';
        } else if (slash) {
            *slash = '\0';
        } else {
            return;
        }
    }
    if (!is_dir(path)) return;
    char *argv[] = { "xdg-open", path, NULL };
    (void)spawn_detached(argv);
}

// ---- Now Playing metadata & MPRIS2 (GDBus / gio-2.0)

typedef struct {
    char name[512];
    char by[512];
    char album[512];
    double length;
    double at;
    double at_mono;
    uint64_t track_seq;
    int32_t state;
    uint8_t *art_rgba;
    size_t art_len;
    uint32_t art_side;
} NowMeta;

static pthread_mutex_t g_now_mu = PTHREAD_MUTEX_INITIALIZER;
static NowMeta g_now;

static double mono_seconds(void);

static void copy_bounded(char *dst, size_t cap, const uint8_t *src, uint64_t n) {
    if (cap == 0) return;
    if (!src || n == 0) {
        dst[0] = '\0';
        return;
    }
    size_t len = (n < cap - 1) ? (size_t)n : (cap - 1);
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static void mpris_notify_changed(void);

void bl_now(const uint8_t *name, uint64_t nn, const uint8_t *by, uint64_t bn, const uint8_t *album, uint64_t an, double length, double at, int32_t state) {
    bool changed = false;
    pthread_mutex_lock(&g_now_mu);
    if (state == 0) {
        changed = g_now.state != 0 || g_now.name[0] != '\0';
        g_now.name[0] = '\0';
        g_now.by[0] = '\0';
        g_now.album[0] = '\0';
        g_now.length = 0.0;
        g_now.at = 0.0;
        g_now.at_mono = mono_seconds();
        g_now.state = 0;
    } else {
        char new_name[512], new_by[512], new_album[512];
        copy_bounded(new_name, sizeof(new_name), name, nn);
        copy_bounded(new_by, sizeof(new_by), by, bn);
        copy_bounded(new_album, sizeof(new_album), album, an);
        bool track_changed = strcmp(g_now.name, new_name) != 0 ||
                             strcmp(g_now.by, new_by) != 0 ||
                             strcmp(g_now.album, new_album) != 0 ||
                             g_now.length != length;
        if (track_changed) {
            g_now.track_seq++;
            memcpy(g_now.name, new_name, sizeof(g_now.name));
            memcpy(g_now.by, new_by, sizeof(g_now.by));
            memcpy(g_now.album, new_album, sizeof(g_now.album));
            g_now.length = length;
            changed = true;
        }
        if (g_now.state != state) changed = true;
        g_now.at = at;
        g_now.at_mono = mono_seconds();
        g_now.state = state;
    }
    pthread_mutex_unlock(&g_now_mu);
    if (changed) mpris_notify_changed();
}

void bl_art(const uint8_t *rgba, uint64_t n, uint32_t side) {
    pthread_mutex_lock(&g_now_mu);
    free(g_now.art_rgba);
    g_now.art_rgba = NULL;
    g_now.art_len = 0;
    g_now.art_side = 0;
    if (rgba && side > 0 && side <= 4096 && n == (uint64_t)side * (uint64_t)side * 4u) {
        uint8_t *copy = (uint8_t *)malloc((size_t)n);
        if (copy) {
            memcpy(copy, rgba, (size_t)n);
            g_now.art_rgba = copy;
            g_now.art_len = (size_t)n;
            g_now.art_side = side;
        }
    }
    pthread_mutex_unlock(&g_now_mu);
}

static const gchar g_mpris_xml[] =
    "<node>"
    "  <interface name='org.mpris.MediaPlayer2'>"
    "    <method name='Raise'/>"
    "    <method name='Quit'/>"
    "    <property name='CanQuit' type='b' access='read'/>"
    "    <property name='CanRaise' type='b' access='read'/>"
    "    <property name='HasTrackList' type='b' access='read'/>"
    "    <property name='Identity' type='s' access='read'/>"
    "    <property name='DesktopEntry' type='s' access='read'/>"
    "    <property name='SupportedUriSchemes' type='as' access='read'/>"
    "    <property name='SupportedMimeTypes' type='as' access='read'/>"
    "  </interface>"
    "  <interface name='org.mpris.MediaPlayer2.Player'>"
    "    <method name='Next'/>"
    "    <method name='Previous'/>"
    "    <method name='Pause'/>"
    "    <method name='PlayPause'/>"
    "    <method name='Stop'/>"
    "    <method name='Play'/>"
    "    <method name='Seek'>"
    "      <arg direction='in' name='Offset' type='x'/>"
    "    </method>"
    "    <method name='SetPosition'>"
    "      <arg direction='in' name='TrackId' type='o'/>"
    "      <arg direction='in' name='Position' type='x'/>"
    "    </method>"
    "    <signal name='Seeked'>"
    "      <arg name='Position' type='x'/>"
    "    </signal>"
    "    <property name='PlaybackStatus' type='s' access='read'/>"
    "    <property name='Rate' type='d' access='read'/>"
    "    <property name='Metadata' type='a{sv}' access='read'/>"
    "    <property name='MinimumRate' type='d' access='read'/>"
    "    <property name='MaximumRate' type='d' access='read'/>"
    "    <property name='Position' type='x' access='read'/>"
    "    <property name='CanGoNext' type='b' access='read'/>"
    "    <property name='CanGoPrevious' type='b' access='read'/>"
    "    <property name='CanPlay' type='b' access='read'/>"
    "    <property name='CanPause' type='b' access='read'/>"
    "    <property name='CanSeek' type='b' access='read'/>"
    "    <property name='CanControl' type='b' access='read'/>"
    "  </interface>"
    "</node>";

static pthread_mutex_t g_mpris_mu = PTHREAD_MUTEX_INITIALIZER;
static bool g_mpris_started = false;
static _Atomic bool g_mpris_dirty = false;
static GMainContext *g_mpris_ctx = NULL;
static GDBusConnection *g_mpris_conn = NULL;

static const char *mpris_status_str(int32_t state) {
    if (state == 1) return "Playing";
    if (state == 2) return "Paused";
    return "Stopped";
}

static double mpris_position_locked(void) {
    double pos = g_now.at;
    if (g_now.state == 1 && g_now.at_mono > 0.0) {
        double dt = mono_seconds() - g_now.at_mono;
        if (dt > 0.0) pos += dt;
    }
    if (pos < 0.0) pos = 0.0;
    if (g_now.length > 0.0 && pos > g_now.length) pos = g_now.length;
    return pos;
}

static GVariant *mpris_build_metadata(void) {
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));

    pthread_mutex_lock(&g_now_mu);
    int32_t state = g_now.state;
    uint64_t seq = g_now.track_seq;
    double length = g_now.length;
    char name[512], by[512], album[512];
    memcpy(name, g_now.name, sizeof(name));
    memcpy(by, g_now.by, sizeof(by));
    memcpy(album, g_now.album, sizeof(album));
    pthread_mutex_unlock(&g_now_mu);

    char track_id[96];
    if (state == 0 || name[0] == '\0') {
        g_variant_builder_add(&b, "{sv}", "mpris:trackid",
                              g_variant_new_object_path("/org/mpris/MediaPlayer2/TrackList/NoTrack"));
        return g_variant_builder_end(&b);
    }

    snprintf(track_id, sizeof(track_id), "/org/mpris/MediaPlayer2/Track/%llu",
             (unsigned long long)(seq ? seq : 1));
    g_variant_builder_add(&b, "{sv}", "mpris:trackid", g_variant_new_object_path(track_id));
    if (length > 0.0) {
        g_variant_builder_add(&b, "{sv}", "mpris:length",
                              g_variant_new_int64((gint64)(length * 1e6)));
    }
    if (name[0] != '\0') {
        g_variant_builder_add(&b, "{sv}", "xesam:title", g_variant_new_string(name));
    }
    if (by[0] != '\0') {
        const gchar *artists[] = { by, NULL };
        g_variant_builder_add(&b, "{sv}", "xesam:artist", g_variant_new_strv(artists, 1));
    }
    if (album[0] != '\0') {
        g_variant_builder_add(&b, "{sv}", "xesam:album", g_variant_new_string(album));
    }
    return g_variant_builder_end(&b);
}

static void mpris_emit_seeked(GDBusConnection *conn, gint64 pos_us) {
    (void)g_dbus_connection_emit_signal(
        conn, NULL, "/org/mpris/MediaPlayer2",
        "org.mpris.MediaPlayer2.Player", "Seeked",
        g_variant_new("(x)", pos_us), NULL);
}

static void mpris_root_method(GDBusConnection *conn, const gchar *sender, const gchar *path,
                              const gchar *iface, const gchar *method, GVariant *params,
                              GDBusMethodInvocation *inv, gpointer user_data) {
    (void)conn; (void)sender; (void)path; (void)iface; (void)params; (void)user_data;
    if (g_strcmp0(method, "Raise") == 0) {
        bl_front();
        g_dbus_method_invocation_return_value(inv, NULL);
    } else if (g_strcmp0(method, "Quit") == 0) {
        say(TRAY_QUIT, 0.0);
        g_dbus_method_invocation_return_value(inv, NULL);
    } else {
        g_dbus_method_invocation_return_dbus_error(inv, "org.freedesktop.DBus.Error.UnknownMethod", "Unknown method");
    }
}

static GVariant *mpris_root_get_prop(GDBusConnection *conn, const gchar *sender, const gchar *path,
                                     const gchar *iface, const gchar *prop, GError **error,
                                     gpointer user_data) {
    (void)conn; (void)sender; (void)path; (void)iface; (void)error; (void)user_data;
    if (g_strcmp0(prop, "CanQuit") == 0) return g_variant_new_boolean(TRUE);
    if (g_strcmp0(prop, "CanRaise") == 0) return g_variant_new_boolean(TRUE);
    if (g_strcmp0(prop, "HasTrackList") == 0) return g_variant_new_boolean(FALSE);
    if (g_strcmp0(prop, "Identity") == 0) return g_variant_new_string("Bloodify");
    if (g_strcmp0(prop, "DesktopEntry") == 0) return g_variant_new_string("bloodify");
    if (g_strcmp0(prop, "SupportedUriSchemes") == 0) {
        const gchar *schemes[] = { "spotify", NULL };
        return g_variant_new_strv(schemes, 1);
    }
    if (g_strcmp0(prop, "SupportedMimeTypes") == 0) {
        const gchar *mimes[] = { NULL };
        return g_variant_new_strv(mimes, 0);
    }
    return NULL;
}

static void mpris_player_method(GDBusConnection *conn, const gchar *sender, const gchar *path,
                                const gchar *iface, const gchar *method, GVariant *params,
                                GDBusMethodInvocation *inv, gpointer user_data) {
    (void)sender; (void)path; (void)iface; (void)user_data;
    if (g_strcmp0(method, "PlayPause") == 0) {
        say(1, 0.0);
        g_dbus_method_invocation_return_value(inv, NULL);
    } else if (g_strcmp0(method, "Next") == 0) {
        say(2, 0.0);
        g_dbus_method_invocation_return_value(inv, NULL);
    } else if (g_strcmp0(method, "Previous") == 0) {
        say(3, 0.0);
        g_dbus_method_invocation_return_value(inv, NULL);
    } else if (g_strcmp0(method, "Play") == 0) {
        say(4, 0.0);
        g_dbus_method_invocation_return_value(inv, NULL);
    } else if (g_strcmp0(method, "Pause") == 0 || g_strcmp0(method, "Stop") == 0) {
        say(5, 0.0);
        g_dbus_method_invocation_return_value(inv, NULL);
    } else if (g_strcmp0(method, "Seek") == 0) {
        gint64 offset_us = 0;
        g_variant_get(params, "(x)", &offset_us);
        pthread_mutex_lock(&g_now_mu);
        double target = mpris_position_locked() + (double)offset_us / 1e6;
        if (target < 0.0) target = 0.0;
        if (g_now.length > 0.0 && target > g_now.length) target = g_now.length;
        pthread_mutex_unlock(&g_now_mu);
        say(6, target);
        mpris_emit_seeked(conn, (gint64)(target * 1e6));
        g_dbus_method_invocation_return_value(inv, NULL);
    } else if (g_strcmp0(method, "SetPosition") == 0) {
        const gchar *tid = NULL;
        gint64 pos_us = 0;
        g_variant_get(params, "(&ox)", &tid, &pos_us);
        if (pos_us >= 0) {
            double target = (double)pos_us / 1e6;
            pthread_mutex_lock(&g_now_mu);
            if (g_now.length > 0.0 && target > g_now.length) target = g_now.length;
            pthread_mutex_unlock(&g_now_mu);
            say(6, target);
            mpris_emit_seeked(conn, (gint64)(target * 1e6));
        }
        g_dbus_method_invocation_return_value(inv, NULL);
    } else {
        g_dbus_method_invocation_return_dbus_error(inv, "org.freedesktop.DBus.Error.UnknownMethod", "Unknown method");
    }
}

static GVariant *mpris_player_get_prop(GDBusConnection *conn, const gchar *sender, const gchar *path,
                                       const gchar *iface, const gchar *prop, GError **error,
                                       gpointer user_data) {
    (void)conn; (void)sender; (void)path; (void)iface; (void)error; (void)user_data;
    if (g_strcmp0(prop, "PlaybackStatus") == 0) {
        pthread_mutex_lock(&g_now_mu);
        int32_t state = g_now.state;
        pthread_mutex_unlock(&g_now_mu);
        return g_variant_new_string(mpris_status_str(state));
    }
    if (g_strcmp0(prop, "Metadata") == 0) return mpris_build_metadata();
    if (g_strcmp0(prop, "Position") == 0) {
        pthread_mutex_lock(&g_now_mu);
        double pos = mpris_position_locked();
        pthread_mutex_unlock(&g_now_mu);
        return g_variant_new_int64((gint64)(pos * 1e6));
    }
    if (g_strcmp0(prop, "Rate") == 0 || g_strcmp0(prop, "MinimumRate") == 0 || g_strcmp0(prop, "MaximumRate") == 0) {
        return g_variant_new_double(1.0);
    }
    if (g_strcmp0(prop, "CanGoNext") == 0 || g_strcmp0(prop, "CanGoPrevious") == 0 ||
        g_strcmp0(prop, "CanPlay") == 0 || g_strcmp0(prop, "CanPause") == 0 ||
        g_strcmp0(prop, "CanSeek") == 0 || g_strcmp0(prop, "CanControl") == 0) {
        return g_variant_new_boolean(TRUE);
    }
    return NULL;
}

static void tray_changed(GDBusConnection *conn);
static gboolean mpris_emit_changed_cb(gpointer user_data) {
    (void)user_data;
    atomic_store(&g_mpris_dirty, false);

    pthread_mutex_lock(&g_mpris_mu);
    GDBusConnection *conn = g_mpris_conn ? g_object_ref(g_mpris_conn) : NULL;
    pthread_mutex_unlock(&g_mpris_mu);
    if (!conn) return G_SOURCE_REMOVE;

    pthread_mutex_lock(&g_now_mu);
    int32_t state = g_now.state;
    pthread_mutex_unlock(&g_now_mu);

    GVariantBuilder changed;
    g_variant_builder_init(&changed, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&changed, "{sv}", "PlaybackStatus", g_variant_new_string(mpris_status_str(state)));
    g_variant_builder_add(&changed, "{sv}", "Metadata", mpris_build_metadata());
    const gchar *invalidated[] = { NULL };

    (void)g_dbus_connection_emit_signal(
        conn, NULL, "/org/mpris/MediaPlayer2",
        "org.freedesktop.DBus.Properties", "PropertiesChanged",
        g_variant_new("(sa{sv}^as)", "org.mpris.MediaPlayer2.Player", &changed, invalidated),
        NULL);
    tray_changed(conn);

    g_object_unref(conn);
    return G_SOURCE_REMOVE;
}

static void mpris_notify_changed(void) {
    pthread_mutex_lock(&g_mpris_mu);
    GMainContext *ctx = g_mpris_ctx ? g_main_context_ref(g_mpris_ctx) : NULL;
    pthread_mutex_unlock(&g_mpris_mu);
    if (!ctx) return;
    if (!atomic_exchange(&g_mpris_dirty, true)) {
        g_main_context_invoke(ctx, mpris_emit_changed_cb, NULL);
    }
    g_main_context_unref(ctx);
}

static const GDBusInterfaceVTable g_mpris_root_vtable = { mpris_root_method, mpris_root_get_prop, NULL, { 0 } };
static const GDBusInterfaceVTable g_mpris_player_vtable = { mpris_player_method, mpris_player_get_prop, NULL, { 0 } };

// ---- the tray: an icon (StatusNotifierItem) and its menu (dbusmenu), on the thread and the bus of the media keys

static const gchar g_tray_xml[] =
    "<node><interface name='org.kde.StatusNotifierItem'>"
    "<method name='Activate'><arg direction='in' type='i'/><arg direction='in' type='i'/></method>"
    "<method name='SecondaryActivate'><arg direction='in' type='i'/><arg direction='in' type='i'/></method>"
    "<method name='ContextMenu'><arg direction='in' type='i'/><arg direction='in' type='i'/></method>"
    "<method name='Scroll'><arg direction='in' type='i'/><arg direction='in' type='s'/></method>"
    "<property name='Category' type='s' access='read'/><property name='Id' type='s' access='read'/>"
    "<property name='Title' type='s' access='read'/><property name='Status' type='s' access='read'/>"
    "<property name='WindowId' type='i' access='read'/><property name='IconName' type='s' access='read'/>"
    "<property name='IconPixmap' type='a(iiay)' access='read'/><property name='ToolTip' type='(sa(iiay)ss)' access='read'/>"
    "<property name='ItemIsMenu' type='b' access='read'/><property name='Menu' type='o' access='read'/>"
    "<signal name='NewToolTip'/>"
    "</interface><interface name='com.canonical.dbusmenu'>"
    "<method name='GetLayout'><arg direction='in' type='i'/><arg direction='in' type='i'/><arg direction='in' type='as'/><arg direction='out' type='u'/><arg direction='out' type='(ia{sv}av)'/></method>"
    "<method name='GetGroupProperties'><arg direction='in' type='ai'/><arg direction='in' type='as'/><arg direction='out' type='a(ia{sv})'/></method>"
    "<method name='GetProperty'><arg direction='in' type='i'/><arg direction='in' type='s'/><arg direction='out' type='v'/></method>"
    "<method name='Event'><arg direction='in' type='i'/><arg direction='in' type='s'/><arg direction='in' type='v'/><arg direction='in' type='u'/></method>"
    "<method name='EventGroup'><arg direction='in' type='a(isvu)'/><arg direction='out' type='ai'/></method>"
    "<method name='AboutToShow'><arg direction='in' type='i'/><arg direction='out' type='b'/></method>"
    "<method name='AboutToShowGroup'><arg direction='in' type='ai'/><arg direction='out' type='ai'/><arg direction='out' type='ai'/></method>"
    "<property name='Version' type='u' access='read'/><property name='TextDirection' type='s' access='read'/>"
    "<property name='Status' type='s' access='read'/><property name='IconThemePath' type='as' access='read'/>"
    "<signal name='LayoutUpdated'><arg type='u'/><arg type='i'/></signal>"
    "</interface></node>";

// What `bl_next` answers for each line of the menu; see `main.blood`. 0 is a line between them.
static const int32_t g_tray_says[] = {1, 2, 3, 0, TRAY_TOGGLE, TRAY_QUIT};
#define TRAY_LINES ((int32_t)(sizeof g_tray_says / sizeof *g_tray_says))
static _Atomic bool g_tray = false;
static _Atomic uint32_t g_tray_turn = 1;

// The app's icon without the empty edge around it: 64 x 64 dots of alpha, red, green, blue. Made in this folder with
// ffmpeg -i bloodify.png -vf crop=412:412:50:50,scale=64:64:flags=lanczos -pix_fmt argb -f rawvideo tray.argb.inc
static const uint8_t g_tray_dots[] = {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
#embed "tray.argb.inc"
#pragma clang diagnostic pop
};
_Static_assert(sizeof g_tray_dots == 64 * 64 * 4, "the tray's picture is 64 x 64");
static GVariant *tray_picture(void) {
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a(iiay)"));
    g_variant_builder_add(&b, "(ii@ay)", 64, 64, g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, g_tray_dots, sizeof g_tray_dots, 1));
    return g_variant_builder_end(&b);
}

static GVariant *tray_line(int32_t id) {
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    if (id == 0) g_variant_builder_add(&b, "{sv}", "children-display", g_variant_new_string("submenu"));
    if (id < 1 || id > TRAY_LINES) return g_variant_builder_end(&b);
    int32_t what = g_tray_says[id - 1];
    if (!what) {
        g_variant_builder_add(&b, "{sv}", "type", g_variant_new_string("separator"));
        return g_variant_builder_end(&b);
    }
    pthread_mutex_lock(&g_now_mu);
    int32_t state = g_now.state;
    pthread_mutex_unlock(&g_now_mu);
    const char *label = what == 1 ? (state == 1 ? "Pause" : "Play") : what == 2 ? "Next Song" : what == 3 ? "Previous Song"
        : what == TRAY_QUIT ? "Quit" : atomic_load(&g_visible) ? "Hide Bloodify" : "Show Bloodify";
    g_variant_builder_add(&b, "{sv}", "label", g_variant_new_string(label));
    g_variant_builder_add(&b, "{sv}", "enabled", g_variant_new_boolean(what > 3 || state != 0));
    return g_variant_builder_end(&b);
}
static GVariant *tray_layout(int32_t id, int32_t depth) {
    GVariantBuilder kids;
    g_variant_builder_init(&kids, G_VARIANT_TYPE("av"));
    for (int32_t i = 1; id == 0 && depth != 0 && i <= TRAY_LINES; i++) g_variant_builder_add(&kids, "v", tray_layout(i, 0));
    return g_variant_new("(i@a{sv}av)", id, tray_line(id), &kids);
}
static void tray_pick(int32_t id, const gchar *event) {
    if (g_strcmp0(event, "clicked") == 0 && id >= 1 && id <= TRAY_LINES && g_tray_says[id - 1]) say(g_tray_says[id - 1], 0.0);
}

static void tray_method(GDBusConnection *conn, const gchar *sender, const gchar *path, const gchar *iface, const gchar *method, GVariant *params, GDBusMethodInvocation *inv, gpointer user_data) {
    (void)conn; (void)sender; (void)path; (void)iface; (void)user_data;
    GVariant *answer = NULL;
    if (!g_strcmp0(method, "Activate")) say(TRAY_TOGGLE, 0.0);
    else if (!g_strcmp0(method, "SecondaryActivate")) say(1, 0.0);
    else if (!g_strcmp0(method, "Scroll")) {
        gint32 by = 0;
        const gchar *way = NULL;
        g_variant_get(params, "(i&s)", &by, &way);
        if (by && g_ascii_strcasecmp(way, "horizontal")) say(by > 0 ? 7 : 8, 0.0);
    } else if (!g_strcmp0(method, "GetLayout")) {
        gint32 id = 0, depth = 0;
        g_variant_get_child(params, 0, "i", &id);
        g_variant_get_child(params, 1, "i", &depth);
        answer = g_variant_new("(u@(ia{sv}av))", atomic_load(&g_tray_turn), tray_layout(id, depth));
    } else if (!g_strcmp0(method, "GetGroupProperties")) {
        GVariantBuilder b;
        GVariantIter *ids = NULL;
        gint32 id;
        g_variant_builder_init(&b, G_VARIANT_TYPE("a(ia{sv})"));
        g_variant_get_child(params, 0, "ai", &ids);
        bool all = g_variant_iter_n_children(ids) == 0;
        while (g_variant_iter_next(ids, "i", &id)) g_variant_builder_add(&b, "(i@a{sv})", id, tray_line(id));
        for (id = 0; all && id <= TRAY_LINES; id++) g_variant_builder_add(&b, "(i@a{sv})", id, tray_line(id));
        g_variant_iter_free(ids);
        answer = g_variant_new("(a(ia{sv}))", &b);
    } else if (!g_strcmp0(method, "GetProperty")) {
        gint32 id = 0;
        const gchar *name = NULL;
        g_variant_get(params, "(i&s)", &id, &name);
        GVariant *all = g_variant_ref_sink(tray_line(id)), *one = g_variant_lookup_value(all, name, NULL);
        answer = g_variant_new("(v)", one ? one : g_variant_new_string(""));
        if (one) g_variant_unref(one);
        g_variant_unref(all);
    } else if (!g_strcmp0(method, "Event")) {
        gint32 id = 0;
        const gchar *event = NULL;
        g_variant_get_child(params, 0, "i", &id);
        g_variant_get_child(params, 1, "&s", &event);
        tray_pick(id, event);
    } else if (!g_strcmp0(method, "EventGroup")) {
        GVariantIter *events = NULL;
        gint32 id;
        const gchar *event;
        g_variant_get_child(params, 0, "a(isvu)", &events);
        while (g_variant_iter_next(events, "(i&svu)", &id, &event, NULL, NULL)) tray_pick(id, event);
        g_variant_iter_free(events);
        answer = g_variant_new("(ai)", NULL);
    } else if (!g_strcmp0(method, "AboutToShow")) answer = g_variant_new("(b)", FALSE);
    else if (!g_strcmp0(method, "AboutToShowGroup")) answer = g_variant_new("(aiai)", NULL, NULL);
    g_dbus_method_invocation_return_value(inv, answer);
}

static GVariant *tray_get_prop(GDBusConnection *conn, const gchar *sender, const gchar *path, const gchar *iface, const gchar *prop, GError **error, gpointer user_data) {
    (void)conn; (void)sender; (void)path; (void)error; (void)user_data;
    if (!g_strcmp0(iface, "com.canonical.dbusmenu")) {
        if (!g_strcmp0(prop, "Version")) return g_variant_new_uint32(3);
        if (!g_strcmp0(prop, "TextDirection")) return g_variant_new_string("ltr");
        if (!g_strcmp0(prop, "Status")) return g_variant_new_string("normal");
        return g_variant_new_strv(NULL, 0);
    }
    if (!g_strcmp0(prop, "Category")) return g_variant_new_string("ApplicationStatus");
    if (!g_strcmp0(prop, "Id")) return g_variant_new_string("bloodify");
    if (!g_strcmp0(prop, "Title")) return g_variant_new_string("Bloodify");
    if (!g_strcmp0(prop, "Status")) return g_variant_new_string("Active");
    if (!g_strcmp0(prop, "WindowId")) return g_variant_new_int32(0);
    if (!g_strcmp0(prop, "IconPixmap")) return tray_picture();
    if (!g_strcmp0(prop, "ItemIsMenu")) return g_variant_new_boolean(FALSE);
    if (!g_strcmp0(prop, "Menu")) return g_variant_new_object_path("/MenuBar");
    if (!g_strcmp0(prop, "ToolTip")) {
        pthread_mutex_lock(&g_now_mu);
        gchar *name = g_utf8_make_valid(g_now.state && g_now.name[0] ? g_now.name : "Bloodify", -1), *by = g_utf8_make_valid(g_now.state ? g_now.by : "", -1);
        pthread_mutex_unlock(&g_now_mu);
        GVariant *v = g_variant_new("(sa(iiay)ss)", "", NULL, name, by);
        g_free(name);
        g_free(by);
        return v;
    }
    return g_variant_new_string("");
}
static const GDBusInterfaceVTable g_tray_vtable = { tray_method, tray_get_prop, NULL, { 0 } };

static void tray_changed(GDBusConnection *conn) {
    if (!atomic_load(&g_tray)) return;
    (void)g_dbus_connection_emit_signal(conn, NULL, "/StatusNotifierItem", "org.kde.StatusNotifierItem", "NewToolTip", NULL, NULL);
    (void)g_dbus_connection_emit_signal(conn, NULL, "/MenuBar", "com.canonical.dbusmenu", "LayoutUpdated", g_variant_new("(ui)", atomic_fetch_add(&g_tray_turn, 1) + 1, 0), NULL);
}

static void tray_taken(GObject *conn, GAsyncResult *r, gpointer user_data) {
    (void)user_data;
    GVariant *v = g_dbus_connection_call_finish(G_DBUS_CONNECTION(conn), r, NULL);
    atomic_store(&g_tray, v != NULL);
    if (v) g_variant_unref(v);
    bl_wake();
}
// A bar that starts later, or again, is told too.
static void tray_there(GDBusConnection *conn, const gchar *name, const gchar *owner, gpointer user_data) {
    (void)owner; (void)user_data;
    g_dbus_connection_call(conn, name, "/StatusNotifierWatcher", "org.kde.StatusNotifierWatcher", "RegisterStatusNotifierItem", g_variant_new("(s)", g_dbus_connection_get_unique_name(conn)), NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, tray_taken, NULL);
}
static void tray_gone(GDBusConnection *conn, const gchar *name, gpointer user_data) {
    (void)conn; (void)name; (void)user_data;
    atomic_store(&g_tray, false);
    bl_wake();
}
static void tray_start(GDBusConnection *conn) {
    GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(g_tray_xml, NULL);
    if (!node) return;
    if (g_dbus_connection_register_object(conn, "/StatusNotifierItem", node->interfaces[0], &g_tray_vtable, NULL, NULL, NULL) &&
        g_dbus_connection_register_object(conn, "/MenuBar", node->interfaces[1], &g_tray_vtable, NULL, NULL, NULL))
        (void)g_bus_watch_name_on_connection(conn, "org.kde.StatusNotifierWatcher", G_BUS_NAME_WATCHER_FLAGS_NONE, tray_there, tray_gone, NULL, NULL);
    g_dbus_node_info_unref(node);
}

// Whether there is an icon that brings the window back.
int32_t bl_tray(void) { return atomic_load(&g_tray); }
// The window was put away, or is back.
void bl_away(int32_t away) {
    atomic_store(&g_visible, !away);
    mpris_notify_changed();
}

static void *mpris_thread(void *arg) {
    (void)arg;
    GError *err = NULL;
    GDBusConnection *conn = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &err);
    if (!conn) {
        g_clear_error(&err);
        return NULL;
    }
    g_dbus_connection_set_exit_on_close(conn, FALSE);

    GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(g_mpris_xml, &err);
    if (!node) {
        g_clear_error(&err);
        g_object_unref(conn);
        return NULL;
    }

    GMainContext *ctx = g_main_context_new();
    g_main_context_push_thread_default(ctx);
    GMainLoop *loop = g_main_loop_new(ctx, FALSE);

    guint root_id = g_dbus_connection_register_object(
        conn, "/org/mpris/MediaPlayer2", node->interfaces[0],
        &g_mpris_root_vtable, NULL, NULL, &err);
    guint player_id = 0;
    if (root_id != 0) {
        player_id = g_dbus_connection_register_object(
            conn, "/org/mpris/MediaPlayer2", node->interfaces[1],
            &g_mpris_player_vtable, NULL, NULL, &err);
    }
    g_clear_error(&err);
    g_dbus_node_info_unref(node);

    if (root_id == 0 || player_id == 0) {
        if (root_id != 0) g_dbus_connection_unregister_object(conn, root_id);
        if (player_id != 0) g_dbus_connection_unregister_object(conn, player_id);
        g_main_loop_unref(loop);
        g_main_context_pop_thread_default(ctx);
        g_main_context_unref(ctx);
        g_object_unref(conn);
        return NULL;
    }

    guint owner_id = g_bus_own_name_on_connection(
        conn, "org.mpris.MediaPlayer2.bloodify", G_BUS_NAME_OWNER_FLAGS_NONE,
        NULL, NULL, NULL, NULL);

    pthread_mutex_lock(&g_mpris_mu);
    g_mpris_ctx = g_main_context_ref(ctx);
    g_mpris_conn = g_object_ref(conn);
    pthread_mutex_unlock(&g_mpris_mu);

    tray_start(conn);
    g_main_loop_run(loop);

    pthread_mutex_lock(&g_mpris_mu);
    if (g_mpris_conn) { g_object_unref(g_mpris_conn); g_mpris_conn = NULL; }
    if (g_mpris_ctx) { g_main_context_unref(g_mpris_ctx); g_mpris_ctx = NULL; }
    pthread_mutex_unlock(&g_mpris_mu);

    g_bus_unown_name(owner_id);
    g_dbus_connection_unregister_object(conn, player_id);
    g_dbus_connection_unregister_object(conn, root_id);
    g_main_loop_unref(loop);
    g_main_context_pop_thread_default(ctx);
    g_main_context_unref(ctx);
    g_object_unref(conn);
    return NULL;
}

static void mpris_start(void) {
    pthread_mutex_lock(&g_mpris_mu);
    if (g_mpris_started) {
        pthread_mutex_unlock(&g_mpris_mu);
        return;
    }
    g_mpris_started = true;
    pthread_mutex_unlock(&g_mpris_mu);

    pthread_t th;
    if (pthread_create(&th, NULL, mpris_thread, NULL) == 0) {
        pthread_detach(th);
    }
}

// ---- textures: sheets of bytes, as the window takes no texture of the visuals' device

extern uint64_t vl_sheet_new(uint64_t w, uint64_t h); // visuals/linux/gpu.c
extern void vl_sheet_free(uint64_t t);

void bl_texture_free(uint64_t t) { vl_sheet_free(t); }

// The second half is for Metal's other view of the same pictures.
int32_t bl_textures(uint64_t w, uint64_t h, uint64_t *out, uint64_t n) {
    for (uint64_t i = 0; i < n; i++) out[i] = 0;
    for (uint64_t i = 0; i < n / 2; i++) {
        out[i] = vl_sheet_new(w, h);
        if (out[i]) continue;
        while (i--) { vl_sheet_free(out[i]); out[i] = 0; }
        return 0;
    }
    return 1;
}

// ---- diagnostics & process info

static double mono_seconds(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0.0;
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

int32_t bl_pid(void) { return (int32_t)getpid(); }

#define STEP_CAP 40
#define STEP_TEXT_CAP 256

typedef struct {
    double when;
    char text[STEP_TEXT_CAP];
} Step;

static pthread_mutex_t g_steps_mu = PTHREAD_MUTEX_INITIALIZER;
static Step g_steps[STEP_CAP];
static size_t g_step_head = 0;
static size_t g_step_count = 0;

void bl_step(const uint8_t *s, uint64_t n) {
    if (!s || n == 0) return;
    uint64_t start = 0;
    uint64_t end = n;
    while (start < end && (s[start] == '+' || s[start] == ' ')) start++;
    while (end > start && (s[end - 1] == '+' || s[end - 1] == ' ')) end--;

    // Strip leading "<n> ms: " prefix when present, matching `bloodify.m`.
    for (uint64_t i = start; i + 5 <= end; i++) {
        if (memcmp(s + i, " ms: ", 5) == 0) {
            start = i + 5;
            break;
        }
    }

    Step entry;
    entry.when = mono_seconds();
    size_t tlen = (end - start < STEP_TEXT_CAP - 1) ? (size_t)(end - start) : (STEP_TEXT_CAP - 1);
    if (tlen > 0) memcpy(entry.text, s + start, tlen);
    entry.text[tlen] = '\0';

    pthread_mutex_lock(&g_steps_mu);
    size_t idx = (g_step_head + g_step_count) % STEP_CAP;
    g_steps[idx] = entry;
    if (g_step_count < STEP_CAP) {
        g_step_count++;
    } else {
        g_step_head = (g_step_head + 1) % STEP_CAP;
    }
    pthread_mutex_unlock(&g_steps_mu);
}

void bl_details(const uint8_t *why, uint64_t n) {
    char out[16384];
    size_t off = 0;
    struct utsname u;
    memset(&u, 0, sizeof(u));
    (void)uname(&u);

    int hdr = snprintf(out, sizeof(out), "Bloodify, Linux (%s %s %s)\n", u.sysname, u.release, u.machine);
    if (hdr > 0) off = (size_t)hdr < sizeof(out) ? (size_t)hdr : sizeof(out) - 1;

    if (why && n > 0 && off + 1 < sizeof(out)) {
        size_t wlen = (n < sizeof(out) - off - 2) ? (size_t)n : (sizeof(out) - off - 2);
        memcpy(out + off, why, wlen);
        off += wlen;
        out[off++] = '\n';
        out[off] = '\0';
    }

    int sep = snprintf(out + off, sizeof(out) - off, "Steps, in seconds before now:\n");
    if (sep > 0) {
        size_t slen = (size_t)sep;
        off = (off + slen < sizeof(out)) ? (off + slen) : sizeof(out) - 1;
    }

    double now = mono_seconds();
    pthread_mutex_lock(&g_steps_mu);
    for (size_t i = 0; i < g_step_count && off + 1 < sizeof(out); i++) {
        const Step *st = &g_steps[(g_step_head + i) % STEP_CAP];
        int line = snprintf(out + off, sizeof(out) - off, "%8.1f  %s\n", now - st->when, st->text);
        if (line > 0) {
            size_t llen = (size_t)line;
            off = (off + llen < sizeof(out)) ? (off + llen) : sizeof(out) - 1;
        }
    }
    pthread_mutex_unlock(&g_steps_mu);

    bl_copy((const uint8_t *)out, (uint64_t)off);
}

// Resolves directory containing `fonts/` beside `/proc/self/exe` or in `../share/bloodify/`.
uint64_t bl_resources(uint8_t *out, uint64_t room) {
    if (!out || room == 0) return 0;
    char exe[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n <= 0) return 0;
    exe[n] = '\0';
    char *slash = strrchr(exe, '/');
    if (!slash) return 0;
    if (slash == exe) {
        exe[1] = '\0';
    } else {
        *slash = '\0';
    }

    char cand[PATH_MAX];
    char probe[PATH_MAX];
    char resolved[PATH_MAX];
    const char *chosen = NULL;

    // 1. Sibling `fonts/` next to the binary.
    if (snprintf(probe, sizeof(probe), "%s/fonts", exe) < (int)sizeof(probe) && is_dir(probe)) {
        chosen = exe;
    }
    // 2. `<exe_dir>/../share/bloodify/fonts`.
    if (!chosen && snprintf(cand, sizeof(cand), "%s/../share/bloodify", exe) < (int)sizeof(cand)) {
        if (snprintf(probe, sizeof(probe), "%s/fonts", cand) < (int)sizeof(probe) && is_dir(probe)) {
            if (realpath(cand, resolved)) {
                chosen = resolved;
            } else {
                chosen = cand;
            }
        }
    }
    if (!chosen) return 0;
    uint64_t len = (uint64_t)strlen(chosen);
    if (len > room) return 0;
    memcpy(out, chosen, (size_t)len);
    return len;
}

// The family of the system's font for a language; 0 when none knows it.
uint64_t bl_font_for(const uint8_t *lang, uint64_t n, uint8_t *out, uint64_t room) {
    char name[16];
    if (!n || n >= sizeof name || !FcInit()) return 0;
    memcpy(name, lang, n);
    name[n] = 0;
    FcPattern *p = FcPatternCreate(), *m = NULL;
    FcLangSet *want = FcLangSetCreate(), *has = NULL;
    FcResult r;
    uint64_t k = 0;
    if (p && want && FcLangSetAdd(want, (const FcChar8 *)name)) {
        FcPatternAddString(p, FC_FAMILY, (const FcChar8 *)"sans-serif");
        FcPatternAddLangSet(p, FC_LANG, want);
        FcConfigSubstitute(NULL, p, FcMatchPattern);
        FcDefaultSubstitute(p);
        m = FcFontMatch(NULL, p, &r);
        FcChar8 *family = NULL;
        // It always answers something: that counts only if it has the letters.
        if (m && FcPatternGetLangSet(m, FC_LANG, 0, &has) == FcResultMatch && FcLangSetHasLang(has, (const FcChar8 *)name) != FcLangDifferentLang && FcPatternGetString(m, FC_FAMILY, 0, &family) == FcResultMatch) {
            k = strlen((const char *)family);
            if (k <= room) memcpy(out, family, k); else k = 0;
        }
    }
    if (m) FcPatternDestroy(m);
    if (want) FcLangSetDestroy(want);
    if (p) FcPatternDestroy(p);
    return k;
}

static bool read_proc_kb(const char *path, const char *key, double *out_kb) {
    FILE *f = fopen(path, "r");
    if (!f) return false;
    size_t klen = strlen(key);
    char line[256];
    bool found = false;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, key, klen) == 0) {
            char *p = line + klen;
            while (*p == ' ' || *p == '\t') p++;
            char *end = NULL;
            double v = strtod(p, &end);
            if (end != p && v >= 0.0) {
                *out_kb = v;
                found = true;
                break;
            }
        }
    }
    fclose(f);
    return found;
}

double bl_memory(void) {
    double kb = 0.0;
    if (read_proc_kb("/proc/self/smaps_rollup", "Pss:", &kb)) return kb / 1024.0;
    if (read_proc_kb("/proc/self/smaps_rollup", "Rss:", &kb)) return kb / 1024.0;
    if (read_proc_kb("/proc/self/status", "VmRSS:", &kb)) return kb / 1024.0;
    return 0.0;
}

double bl_cpu(void) {
    struct rusage r;
    if (getrusage(RUSAGE_SELF, &r) != 0) return 0.0;
    return (double)r.ru_utime.tv_sec + (double)r.ru_stime.tv_sec +
           (double)(r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e6;
}

void bl_give_back(void) {
#ifdef __GLIBC__
    (void)malloc_trim(0);
#endif
}

// Everything is saved before `bl_leave()` is called; exit without waiting on network threads.
void bl_leave(void) { _exit(0); }

/* Spotify's links are for Windows only so far. */
void bl_links(void) {}

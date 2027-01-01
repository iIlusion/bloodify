// What librespot asks of Linux: HTTPS and RFC 6455 WebSocket through libcurl, one secret in libsecret
// with a mode-0600 XDG fallback, disk cache with LRU eviction, and the system's version.
// Every call takes plain bytes; a handle must be dropped or closed by its owner.
#define _GNU_SOURCE

#include <ctype.h>
#include <curl/curl.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <glib.h>
#include <libsecret/secret.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

// Matches mac.blood KEY_NOT_FOUND so existing Vault code behaves identically.
#define BM_KEY_NOT_FOUND (-25300)
#define BM_KEY_BUF_SMALL (-25299)
#define BM_MAX_WS_MSG    (16u << 20)
#define BM_WS_HDR_MAX    (16u << 10)
#define BM_WS_GUID       "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

static pthread_once_t curl_once = PTHREAD_ONCE_INIT;
static void init_curl(void) { curl_global_init(CURL_GLOBAL_DEFAULT); }

static int64_t now_mono_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000);
}

static void init_mono_cond(pthread_cond_t *cond) {
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(cond, &attr);
    pthread_condattr_destroy(&attr);
}

static char *dup_bytes(const uint8_t *p, size_t n) {
    char *s = malloc(n + 1);
    if (!s) return NULL;
    if (n && p) memcpy(s, p, n);
    s[n] = '\0';
    return s;
}

static bool has_nul_or_ctl(const uint8_t *p, size_t n, bool allow_crlf) {
    for (size_t i = 0; i < n; i++) {
        uint8_t c = p[i];
        if (c == 0) return true;
        if (!allow_crlf && (c == '\r' || c == '\n')) return true;
    }
    return false;
}

static size_t copy_out_exact(const char *s, size_t len, uint8_t *out, size_t cap) {
    if (!out || len >= cap) return 0;
    if (len) memcpy(out, s, len);
    return len;
}

static void fill_random(uint8_t *buf, size_t n) {
    size_t got = 0;
    while (got < n) {
        ssize_t k = getrandom(buf + got, n - got, 0);
        if (k < 0) {
            if (errno == EINTR) continue;
            break;
        }
        got += (size_t)k;
    }
    if (got < n) {
        int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            while (got < n) {
                ssize_t k = read(fd, buf + got, n - got);
                if (k <= 0) {
                    if (k < 0 && errno == EINTR) continue;
                    break;
                }
                got += (size_t)k;
            }
            close(fd);
        }
    }
}

// ---- SHA-1 (RFC 3174) and Base64 (RFC 4648) for WS handshake and vault paths/encoding

typedef struct {
    uint32_t state[5];
    uint64_t count;
    uint8_t buf[64];
} Sha1;

static uint32_t rotl32(uint32_t x, unsigned n) { return (x << n) | (x >> (32u - n)); }

static void sha1_block(Sha1 *c, const uint8_t b[64]) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)b[i * 4] << 24) | ((uint32_t)b[i * 4 + 1] << 16) |
               ((uint32_t)b[i * 4 + 2] << 8) | (uint32_t)b[i * 4 + 3];
    }
    for (int i = 16; i < 80; i++) {
        w[i] = rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }
    uint32_t a = c->state[0], b1 = c->state[1], c1 = c->state[2], d = c->state[3], e = c->state[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20)      { f = (b1 & c1) | ((~b1) & d); k = 0x5A827999u; }
        else if (i < 40) { f = b1 ^ c1 ^ d;             k = 0x6ED9EBA1u; }
        else if (i < 60) { f = (b1 & c1) | (b1 & d) | (c1 & d); k = 0x8F1BBCDCu; }
        else             { f = b1 ^ c1 ^ d;             k = 0xCA62C1D6u; }
        uint32_t t = rotl32(a, 5) + f + e + k + w[i];
        e = d; d = c1; c1 = rotl32(b1, 30); b1 = a; a = t;
    }
    c->state[0] += a; c->state[1] += b1; c->state[2] += c1; c->state[3] += d; c->state[4] += e;
}

static void sha1_init(Sha1 *c) {
    c->state[0] = 0x67452301u;
    c->state[1] = 0xEFCDAB89u;
    c->state[2] = 0x98BADCFEu;
    c->state[3] = 0x10325476u;
    c->state[4] = 0xC3D2E1F0u;
    c->count = 0;
}

static void sha1_update(Sha1 *c, const void *data, size_t len) {
    const uint8_t *p = data;
    size_t idx = (size_t)(c->count & 63u);
    c->count += len;
    while (len > 0) {
        size_t take = 64 - idx;
        if (take > len) take = len;
        memcpy(c->buf + idx, p, take);
        idx += take; p += take; len -= take;
        if (idx == 64) { sha1_block(c, c->buf); idx = 0; }
    }
}

static void sha1_final(Sha1 *c, uint8_t out[20]) {
    uint64_t bits = c->count * 8u;
    uint8_t pad = 0x80;
    sha1_update(c, &pad, 1);
    pad = 0;
    while ((c->count & 63u) != 56u) sha1_update(c, &pad, 1);
    uint8_t lenb[8];
    for (int i = 0; i < 8; i++) lenb[i] = (uint8_t)(bits >> (56 - i * 8));
    sha1_update(c, lenb, 8);
    for (int i = 0; i < 5; i++) {
        out[i * 4]     = (uint8_t)(c->state[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(c->state[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(c->state[i] >> 8);
        out[i * 4 + 3] = (uint8_t)(c->state[i]);
    }
}

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static size_t b64_encode(const uint8_t *in, size_t n, char *out) {
    size_t j = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16;
        if (i + 1 < n) v |= (uint32_t)in[i + 1] << 8;
        if (i + 2 < n) v |= (uint32_t)in[i + 2];
        out[j++] = B64[(v >> 18) & 63];
        out[j++] = B64[(v >> 12) & 63];
        out[j++] = (i + 1 < n) ? B64[(v >> 6) & 63] : '=';
        out[j++] = (i + 2 < n) ? B64[v & 63] : '=';
    }
    out[j] = '\0';
    return j;
}

static int b64_val(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static bool b64_decode(const char *in, size_t n, uint8_t *out, size_t cap, size_t *out_n) {
    if (n % 4 != 0) return false;
    size_t j = 0;
    for (size_t i = 0; i < n; i += 4) {
        int a = b64_val((unsigned char)in[i]);
        int b = b64_val((unsigned char)in[i + 1]);
        int c = in[i + 2] == '=' ? -2 : b64_val((unsigned char)in[i + 2]);
        int d = in[i + 3] == '=' ? -2 : b64_val((unsigned char)in[i + 3]);
        if (a < 0 || b < 0 || c == -1 || d == -1) return false;
        if (j >= cap) return false;
        out[j++] = (uint8_t)((a << 2) | (b >> 4));
        if (c >= 0) {
            if (j >= cap) return false;
            out[j++] = (uint8_t)(((b & 15) << 4) | (c >> 2));
            if (d >= 0) {
                if (j >= cap) return false;
                out[j++] = (uint8_t)(((c & 3) << 6) | d);
            }
        }
    }
    *out_n = j;
    return true;
}

// ---- Proxy configuration shared by HTTP and WebSocket

static const char *pick_env(const char *const *names, size_t n) {
    for (size_t i = 0; i < n; i++) {
        const char *v = getenv(names[i]);
        if (v && v[0] != '\0') return v;
    }
    return NULL;
}

// Applies HTTPS_PROXY/https_proxy/HTTP_PROXY/http_proxy/ALL_PROXY/all_proxy and NO_PROXY/no_proxy
// explicitly so uppercase variables work reliably for both HTTP and SOCKS5 proxies.
static void apply_proxy_env(CURL *easy, bool is_secure) {
    static const char *const secure_vars[] = { "HTTPS_PROXY", "https_proxy", "ALL_PROXY", "all_proxy" };
    static const char *const plain_vars[]  = { "HTTP_PROXY",  "http_proxy",  "ALL_PROXY", "all_proxy" };
    static const char *const no_vars[]     = { "NO_PROXY",    "no_proxy" };
    const char *proxy = is_secure
        ? pick_env(secure_vars, sizeof(secure_vars) / sizeof(secure_vars[0]))
        : pick_env(plain_vars,  sizeof(plain_vars)  / sizeof(plain_vars[0]));
    const char *noproxy = pick_env(no_vars, sizeof(no_vars) / sizeof(no_vars[0]));
    curl_easy_setopt(easy, CURLOPT_PROXY, proxy ? proxy : "");
    curl_easy_setopt(easy, CURLOPT_NOPROXY, noproxy ? noproxy : "");
}

static char *trim_ows(char *s, size_t *len) {
    size_t n = *len;
    while (n > 0 && (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')) { s++; n--; }
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) n--;
    *len = n;
    return s;
}

// ---- Byte buffer helper

typedef struct {
    uint8_t *p;
    size_t len;
    size_t cap;
} Buf;

static bool buf_push(Buf *b, const void *data, size_t n) {
    if (n == 0) return true;
    if (b->len + n > b->cap) {
        size_t ncap = b->cap ? b->cap * 2 : 1024;
        while (ncap < b->len + n) ncap *= 2;
        uint8_t *np = realloc(b->p, ncap);
        if (!np) return false;
        b->p = np;
        b->cap = ncap;
    }
    memcpy(b->p + b->len, data, n);
    b->len += n;
    return true;
}

static void buf_free(Buf *b) {
    free(b->p);
    b->p = NULL; b->len = 0; b->cap = 0;
}

// ---- Async HTTP via libcurl multi + pthread

static _Atomic int64_t under_way = 0;

typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t cond;
    pthread_t th;
    bool th_started;

    CURLM *multi;
    _Atomic bool cancel;

    char *method;
    char *url;
    char *req_headers;
    uint8_t *req_body;
    size_t req_body_len;
    uint32_t timeout_ms;
    bool is_secure;

    Buf resp_body;
    size_t taken;
    Buf resp_headers; // lines of "Name: value\n"
    int32_t status;
    char why[512];
    bool done;
    bool failed;
} BMHttp;

static bool parse_url_scheme_host(const char *url, char **scheme_out, bool *has_host) {
    if (strncasecmp(url, "https://", 8) == 0) {
        char c = url[8];
        if (c == '\0' || c == '/' || c == '?' || c == '#' || c == ':') return false;
    } else if (strncasecmp(url, "http://", 7) == 0) {
        char c = url[7];
        if (c == '\0' || c == '/' || c == '?' || c == '#' || c == ':') return false;
    } else {
        return false;
    }
    CURLU *u = curl_url();
    if (!u) return false;
    CURLUcode rc = curl_url_set(u, CURLUPART_URL, url, 0);
    if (rc != CURLUE_OK) { curl_url_cleanup(u); return false; }
    char *scheme = NULL, *host = NULL;
    CURLUcode sc = curl_url_get(u, CURLUPART_SCHEME, &scheme, 0);
    CURLUcode hc = curl_url_get(u, CURLUPART_HOST, &host, 0);
    bool ok = (sc == CURLUE_OK && hc == CURLUE_OK && scheme && host && host[0] != '\0');
    if (ok && scheme_out) *scheme_out = strdup(scheme);
    if (has_host) *has_host = ok;
    if (scheme) curl_free(scheme);
    if (host) curl_free(host);
    curl_url_cleanup(u);
    return ok;
}

static size_t http_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    BMHttp *q = userdata;
    size_t n = size * nmemb;
    if (atomic_load(&q->cancel)) return 0;
    pthread_mutex_lock(&q->mu);
    bool ok = buf_push(&q->resp_body, ptr, n);
    pthread_cond_broadcast(&q->cond);
    pthread_mutex_unlock(&q->mu);
    return ok ? n : 0;
}

static size_t http_header_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    BMHttp *q = userdata;
    size_t n = size * nmemb;
    if (atomic_load(&q->cancel)) return 0;
    size_t len = n;
    char *line = trim_ows(ptr, &len);
    pthread_mutex_lock(&q->mu);
    if (len >= 5 && strncasecmp(line, "HTTP/", 5) == 0) {
        q->resp_headers.len = 0;
        const char *sp = memchr(line, ' ', len);
        if (sp && (size_t)(sp - line) + 1 < len) {
            int code = atoi(sp + 1);
            if (code >= 200 || code == 101) q->status = code;
        }
    } else if (len > 0) {
        const char *colon = memchr(line, ':', len);
        if (colon) {
            size_t kn = (size_t)(colon - line);
            size_t vn = len - kn - 1;
            char *val = trim_ows((char *)(colon + 1), &vn);
            buf_push(&q->resp_headers, line, kn);
            buf_push(&q->resp_headers, ": ", 2);
            buf_push(&q->resp_headers, val, vn);
            buf_push(&q->resp_headers, "\n", 1);
        }
    } else {
        pthread_cond_broadcast(&q->cond);
    }
    pthread_mutex_unlock(&q->mu);
    return n;
}

static int http_xfer_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    BMHttp *q = clientp;
    return atomic_load(&q->cancel) ? 1 : 0;
}

static struct curl_slist *build_req_headers(const char *raw, bool *has_expect) {
    struct curl_slist *list = NULL;
    if (!raw || !raw[0]) return NULL;
    const char *p = raw;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        while (len > 0 && p[len - 1] == '\r') len--;
        if (len > 0) {
            const char *colon = memchr(p, ':', len);
            if (colon) {
                size_t kn = (size_t)(colon - p);
                const char *vp = colon + 1;
                size_t vn = len - kn - 1;
                while (vn > 0 && (*vp == ' ' || *vp == '\t')) { vp++; vn--; }
                if (kn == 6 && strncasecmp(p, "Expect", 6) == 0) *has_expect = true;
                char *entry = malloc(kn + vn + 4);
                if (entry) {
                    memcpy(entry, p, kn);
                    if (vn == 0) {
                        entry[kn] = ';';
                        entry[kn + 1] = '\0';
                    } else {
                        entry[kn] = ':';
                        entry[kn + 1] = ' ';
                        memcpy(entry + kn + 2, vp, vn);
                        entry[kn + 2 + vn] = '\0';
                    }
                    list = curl_slist_append(list, entry);
                    free(entry);
                }
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    return list;
}

static void *http_thread(void *arg) {
    BMHttp *q = arg;
    CURL *easy = curl_easy_init();
    struct curl_slist *hdrs = NULL;
    CURLcode res = CURLE_FAILED_INIT;

    if (!easy || !q->multi) {
        pthread_mutex_lock(&q->mu);
        snprintf(q->why, sizeof(q->why), "could not initialize HTTP client");
        q->failed = true;
        q->done = true;
        atomic_fetch_sub(&under_way, 1);
        pthread_cond_broadcast(&q->cond);
        pthread_mutex_unlock(&q->mu);
        if (easy) curl_easy_cleanup(easy);
        return NULL;
    }

    curl_easy_setopt(easy, CURLOPT_URL, q->url);
    curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
    // Redirects are returned as answers: sign-in headers must never travel to another host.
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, http_write_cb);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, q);
    curl_easy_setopt(easy, CURLOPT_HEADERFUNCTION, http_header_cb);
    curl_easy_setopt(easy, CURLOPT_HEADERDATA, q);
    curl_easy_setopt(easy, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(easy, CURLOPT_XFERINFOFUNCTION, http_xfer_cb);
    curl_easy_setopt(easy, CURLOPT_XFERINFODATA, q);
    apply_proxy_env(easy, q->is_secure);

    if (q->timeout_ms > 0) {
        curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS, (long)q->timeout_ms);
        long low_s = (long)((q->timeout_ms + 999u) / 1000u);
        curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, low_s);
    }

    bool has_expect = false;
    hdrs = build_req_headers(q->req_headers, &has_expect);
    if (!has_expect && q->req_body_len > 0) {
        hdrs = curl_slist_append(hdrs, "Expect:");
    }
    if (hdrs) curl_easy_setopt(easy, CURLOPT_HTTPHEADER, hdrs);

    if (strcasecmp(q->method, "HEAD") == 0) {
        curl_easy_setopt(easy, CURLOPT_NOBODY, 1L);
    } else if (strcasecmp(q->method, "POST") == 0) {
        curl_easy_setopt(easy, CURLOPT_POST, 1L);
        curl_easy_setopt(easy, CURLOPT_POSTFIELDS, q->req_body_len ? (const char *)q->req_body : "");
        curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)q->req_body_len);
    } else if (strcasecmp(q->method, "GET") != 0 || q->req_body_len > 0) {
        curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, q->method);
        if (q->req_body_len > 0) {
            curl_easy_setopt(easy, CURLOPT_POSTFIELDS, (const char *)q->req_body);
            curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)q->req_body_len);
        }
    }

    curl_multi_add_handle(q->multi, easy);
    int running = 1;
    while (running > 0 && !atomic_load(&q->cancel)) {
        CURLMcode mc = curl_multi_perform(q->multi, &running);
        if (mc != CURLM_OK) { res = CURLE_FAILED_INIT; break; }
        if (running > 0 && !atomic_load(&q->cancel)) {
            curl_multi_poll(q->multi, NULL, 0, 50, NULL);
        }
    }

    int msgs_left = 0;
    CURLMsg *msg;
    while ((msg = curl_multi_info_read(q->multi, &msgs_left)) != NULL) {
        if (msg->msg == CURLMSG_DONE && msg->easy_handle == easy) {
            res = msg->data.result;
        }
    }

    long code = 0;
    curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &code);
    curl_multi_remove_handle(q->multi, easy);
    curl_easy_cleanup(easy);
    if (hdrs) curl_slist_free_all(hdrs);

    pthread_mutex_lock(&q->mu);
    if (code > 0) q->status = (int32_t)code;
    if (res != CURLE_OK || atomic_load(&q->cancel)) {
        // Error text only: never include URL, headers, or credentials.
        if (atomic_load(&q->cancel)) {
            snprintf(q->why, sizeof(q->why), "cancelled (curl %d)", (int)CURLE_ABORTED_BY_CALLBACK);
        } else {
            snprintf(q->why, sizeof(q->why), "%s (curl %d)", curl_easy_strerror(res), (int)res);
        }
        q->failed = true;
    }
    q->done = true;
    atomic_fetch_sub(&under_way, 1);
    pthread_cond_broadcast(&q->cond);
    pthread_mutex_unlock(&q->mu);
    return NULL;
}

uint64_t bm_http_start(const uint8_t *method, size_t mn, const uint8_t *url, size_t un,
                       const uint8_t *headers, size_t hn, const uint8_t *body, size_t bn,
                       uint32_t timeout_ms, int32_t gentle) {
    (void)gentle;
    pthread_once(&curl_once, init_curl);
    if (!url || un == 0 || has_nul_or_ctl(url, un, false)) return 0;
    if (mn == 0 || has_nul_or_ctl(method, mn, false)) return 0;

    char *url_s = dup_bytes(url, un);
    if (!url_s) return 0;
    char *scheme = NULL;
    bool has_host = false;
    bool valid = parse_url_scheme_host(url_s, &scheme, &has_host) && has_host && scheme &&
                 (strcasecmp(scheme, "http") == 0 || strcasecmp(scheme, "https") == 0);
    bool is_secure = scheme && strcasecmp(scheme, "https") == 0;
    free(scheme);
    if (!valid) { free(url_s); return 0; }

    BMHttp *q = calloc(1, sizeof(BMHttp));
    if (!q) { free(url_s); return 0; }
    pthread_mutex_init(&q->mu, NULL);
    init_mono_cond(&q->cond);
    q->url = url_s;
    q->method = dup_bytes(method, mn);
    q->req_headers = dup_bytes(headers, hn);
    if (bn > 0 && body) {
        q->req_body = malloc(bn);
        if (!q->req_body) goto fail;
        memcpy(q->req_body, body, bn);
        q->req_body_len = bn;
    }
    q->timeout_ms = timeout_ms;
    q->is_secure = is_secure;
    q->multi = curl_multi_init();
    if (!q->method || !q->req_headers || !q->multi) goto fail;

    atomic_fetch_add(&under_way, 1);
    if (pthread_create(&q->th, NULL, http_thread, q) != 0) {
        atomic_fetch_sub(&under_way, 1);
        goto fail;
    }
    q->th_started = true;
    return (uint64_t)(uintptr_t)q;

fail:
    if (q->multi) curl_multi_cleanup(q->multi);
    free(q->url);
    free(q->method);
    free(q->req_headers);
    free(q->req_body);
    pthread_cond_destroy(&q->cond);
    pthread_mutex_destroy(&q->mu);
    free(q);
    return 0;
}

int64_t bm_http_under_way(void) { return atomic_load(&under_way); }

int32_t bm_http_state(uint64_t h) {
    if (!h) return 2;
    BMHttp *q = (BMHttp *)(uintptr_t)h;
    pthread_mutex_lock(&q->mu);
    int32_t s = !q->done ? 0 : q->failed ? 2 : 1;
    pthread_mutex_unlock(&q->mu);
    return s;
}

int32_t bm_http_status(uint64_t h) {
    if (!h) return 0;
    BMHttp *q = (BMHttp *)(uintptr_t)h;
    pthread_mutex_lock(&q->mu);
    int32_t s = q->status;
    pthread_mutex_unlock(&q->mu);
    return s;
}

size_t bm_http_header(uint64_t h, const uint8_t *name, size_t nn, uint8_t *out, size_t cap) {
    if (!h || !name || nn == 0 || !out || cap == 0) return 0;
    BMHttp *q = (BMHttp *)(uintptr_t)h;
    Buf found = {0};
    pthread_mutex_lock(&q->mu);
    const char *p = (const char *)q->resp_headers.p;
    size_t rem = q->resp_headers.len;
    while (p && rem > 0) {
        const char *nl = memchr(p, '\n', rem);
        size_t line_len = nl ? (size_t)(nl - p) : rem;
        const char *colon = memchr(p, ':', line_len);
        if (colon) {
            size_t kn = (size_t)(colon - p);
            if (kn == nn && strncasecmp(p, (const char *)name, nn) == 0) {
                const char *vp = colon + 1;
                size_t vn = line_len - kn - 1;
                if (vn > 0 && *vp == ' ') { vp++; vn--; }
                if (found.len > 0) buf_push(&found, ", ", 2);
                buf_push(&found, vp, vn);
            }
        }
        if (!nl) break;
        p = nl + 1;
        rem -= line_len + 1;
    }
    pthread_mutex_unlock(&q->mu);
    size_t n = found.len > 0 ? copy_out_exact((const char *)found.p, found.len, out, cap) : 0;
    buf_free(&found);
    return n;
}

size_t bm_http_why(uint64_t h, uint8_t *out, size_t cap) {
    if (!h || !out || cap == 0) return 0;
    BMHttp *q = (BMHttp *)(uintptr_t)h;
    pthread_mutex_lock(&q->mu);
    size_t n = copy_out_exact(q->why, strlen(q->why), out, cap);
    pthread_mutex_unlock(&q->mu);
    return n;
}

size_t bm_http_take(uint64_t h, uint8_t *out, size_t cap) {
    if (!h || !out || cap == 0) return 0;
    BMHttp *q = (BMHttp *)(uintptr_t)h;
    pthread_mutex_lock(&q->mu);
    size_t n = q->resp_body.len - q->taken;
    if (n > cap) n = cap;
    if (n > 0) {
        memcpy(out, q->resp_body.p + q->taken, n);
        q->taken += n;
        if (q->taken == q->resp_body.len) {
            q->resp_body.len = 0;
            q->taken = 0;
        } else if (q->taken >= 65536 && q->taken * 2 >= q->resp_body.len) {
            size_t left = q->resp_body.len - q->taken;
            memmove(q->resp_body.p, q->resp_body.p + q->taken, left);
            q->resp_body.len = left;
            q->taken = 0;
        }
    }
    pthread_mutex_unlock(&q->mu);
    return n;
}

// For a range, stop on a non-206 status. With n == 0 wait for completion.
static bool needs_bytes(BMHttp *q, uint64_t n, bool range) {
    if (n == 0) return !q->done;
    return !q->done && q->resp_body.len - q->taken < n && (!range || !q->status || q->status == 206);
}
static bool wait_for_bytes(uint64_t h, uint64_t n, uint32_t ms, bool range) {
    if (!h) return false;
    BMHttp *q = (BMHttp *)(uintptr_t)h;
    struct timespec end;
    clock_gettime(CLOCK_MONOTONIC, &end);
    end.tv_sec += ms / 1000;
    end.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (end.tv_nsec >= 1000000000L) { end.tv_sec += 1; end.tv_nsec -= 1000000000L; }
    pthread_mutex_lock(&q->mu);
    while (needs_bytes(q, n, range)) {
        if (pthread_cond_timedwait(&q->cond, &q->mu, &end) == ETIMEDOUT) break;
    }
    bool pending = needs_bytes(q, n, range);
    pthread_mutex_unlock(&q->mu);
    return pending;
}

void bm_http_wait(uint64_t h, uint32_t ms) {
    wait_for_bytes(h, 1, ms, false);
}
int32_t bm_http_pending(uint64_t h, uint64_t n, uint32_t ms) {
    return wait_for_bytes(h, n, ms, true);
}

void bm_http_drop(uint64_t h) {
    if (!h) return;
    BMHttp *q = (BMHttp *)(uintptr_t)h;
    atomic_store(&q->cancel, true);
    if (q->multi) curl_multi_wakeup(q->multi);
    pthread_mutex_lock(&q->mu);
    pthread_cond_broadcast(&q->cond);
    pthread_mutex_unlock(&q->mu);
    if (q->th_started) pthread_join(q->th, NULL);
    if (q->multi) curl_multi_cleanup(q->multi);
    buf_free(&q->resp_body);
    buf_free(&q->resp_headers);
    free(q->url);
    free(q->method);
    free(q->req_headers);
    free(q->req_body);
    pthread_cond_destroy(&q->cond);
    pthread_mutex_destroy(&q->mu);
    free(q);
}

// ---- RFC 6455 WebSocket over libcurl CURLOPT_CONNECT_ONLY (Ubuntu 24.04 libcurl lacks ws/wss)

typedef struct MsgNode {
    uint8_t *data;
    size_t len;
    uint8_t opcode; // used on tx queue
    struct MsgNode *next;
} MsgNode;

typedef struct {
    MsgNode *head;
    MsgNode *tail;
} MsgQueue;

static void q_push(MsgQueue *q, MsgNode *node) {
    node->next = NULL;
    if (q->tail) q->tail->next = node; else q->head = node;
    q->tail = node;
}

static MsgNode *q_pop(MsgQueue *q) {
    MsgNode *n = q->head;
    if (!n) return NULL;
    q->head = n->next;
    if (!q->head) q->tail = NULL;
    n->next = NULL;
    return n;
}

static void q_clear(MsgQueue *q) {
    MsgNode *n;
    while ((n = q_pop(q)) != NULL) { free(n->data); free(n); }
}

typedef struct {
    pthread_mutex_t mu;
    pthread_t th;
    bool th_started;
    int wake_fd[2];

    _Atomic bool cancel;
    bool done;
    int64_t heard_ms;

    char *http_url;
    char *host_hdr;
    char *target;
    bool is_secure;

    MsgQueue rx_msgs;
    MsgQueue tx_msgs;
} BMWs;

static void ws_wake(BMWs *q) {
    if (q->wake_fd[1] >= 0) {
        uint8_t b = 1;
        ssize_t r = write(q->wake_fd[1], &b, 1);
        (void)r;
    }
}

static void ws_drain_wake(BMWs *q) {
    if (q->wake_fd[0] < 0) return;
    uint8_t buf[64];
    while (read(q->wake_fd[0], buf, sizeof(buf)) > 0) {}
}

static void ws_mark_done(BMWs *q) {
    pthread_mutex_lock(&q->mu);
    q->done = true;
    pthread_mutex_unlock(&q->mu);
}

static void ws_mark_heard(BMWs *q) {
    pthread_mutex_lock(&q->mu);
    q->heard_ms = now_mono_ms();
    pthread_mutex_unlock(&q->mu);
}

static int ws_xfer_cb(void *clientp, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
    (void)a; (void)b; (void)c; (void)d;
    BMWs *q = clientp;
    return atomic_load(&q->cancel) ? 1 : 0;
}

static bool ws_send_raw(CURL *easy, curl_socket_t sockfd, BMWs *q, const uint8_t *data, size_t len) {
    size_t sent = 0;
    while (sent < len && !atomic_load(&q->cancel)) {
        size_t n = 0;
        CURLcode rc = curl_easy_send(easy, data + sent, len - sent, &n);
        if (rc == CURLE_OK) {
            sent += n;
        } else if (rc == CURLE_AGAIN) {
            struct pollfd pfd = { .fd = sockfd, .events = POLLOUT };
            poll(&pfd, 1, 50);
        } else {
            return false;
        }
    }
    return sent == len;
}

static bool ws_send_frame(CURL *easy, curl_socket_t sockfd, BMWs *q, uint8_t opcode, const uint8_t *payload, size_t len) {
    uint8_t hdr[14];
    size_t hlen = 0;
    hdr[hlen++] = (uint8_t)(0x80u | (opcode & 0x0Fu));
    if (len < 126) {
        hdr[hlen++] = (uint8_t)(0x80u | len);
    } else if (len <= 65535u) {
        hdr[hlen++] = (uint8_t)(0x80u | 126u);
        hdr[hlen++] = (uint8_t)(len >> 8);
        hdr[hlen++] = (uint8_t)(len & 0xFFu);
    } else {
        hdr[hlen++] = (uint8_t)(0x80u | 127u);
        for (int i = 7; i >= 0; i--) hdr[hlen++] = (uint8_t)((uint64_t)len >> (i * 8));
    }
    uint8_t mask[4];
    fill_random(mask, 4);
    memcpy(hdr + hlen, mask, 4);
    hlen += 4;

    if (!ws_send_raw(easy, sockfd, q, hdr, hlen)) return false;
    if (len == 0) return true;

    uint8_t *masked = malloc(len);
    if (!masked) return false;
    for (size_t i = 0; i < len; i++) masked[i] = payload[i] ^ mask[i & 3];
    bool ok = ws_send_raw(easy, sockfd, q, masked, len);
    free(masked);
    return ok;
}

static bool ws_header_contains_token(const char *hdrs, size_t len, const char *name, const char *token) {
    size_t nn = strlen(name), tn = strlen(token);
    const char *p = hdrs;
    size_t rem = len;
    while (rem > 0) {
        const char *nl = memchr(p, '\n', rem);
        size_t line_len = nl ? (size_t)(nl - p) : rem;
        const char *colon = memchr(p, ':', line_len);
        if (colon && (size_t)(colon - p) == nn && strncasecmp(p, name, nn) == 0) {
            const char *v = colon + 1;
            size_t vn = line_len - nn - 1;
            for (size_t i = 0; i + tn <= vn; i++) {
                if (strncasecmp(v + i, token, tn) == 0) {
                    bool left_ok = (i == 0 || v[i - 1] == ' ' || v[i - 1] == '\t' || v[i - 1] == ',');
                    bool right_ok = (i + tn == vn || v[i + tn] == ' ' || v[i + tn] == '\t' || v[i + tn] == ',' || v[i + tn] == '\r');
                    if (left_ok && right_ok) return true;
                }
            }
        }
        if (!nl) break;
        p = nl + 1;
        rem -= line_len + 1;
    }
    return false;
}

static bool ws_header_equals(const char *hdrs, size_t len, const char *name, const char *expected) {
    size_t nn = strlen(name), en = strlen(expected);
    const char *p = hdrs;
    size_t rem = len;
    while (rem > 0) {
        const char *nl = memchr(p, '\n', rem);
        size_t line_len = nl ? (size_t)(nl - p) : rem;
        const char *colon = memchr(p, ':', line_len);
        if (colon && (size_t)(colon - p) == nn && strncasecmp(p, name, nn) == 0) {
            size_t vn = line_len - nn - 1;
            char *v = trim_ows((char *)(colon + 1), &vn);
            return vn == en && memcmp(v, expected, en) == 0;
        }
        if (!nl) break;
        p = nl + 1;
        rem -= line_len + 1;
    }
    return false;
}

static bool ws_drain_rx(CURL *easy, Buf *rx, bool *eof) {
    uint8_t tmp[4096];
    for (;;) {
        size_t n = 0;
        CURLcode rc = curl_easy_recv(easy, tmp, sizeof(tmp), &n);
        if (rc == CURLE_OK) {
            if (n == 0) { *eof = true; return false; }
            if (!buf_push(rx, tmp, n)) return false;
        } else if (rc == CURLE_AGAIN) {
            return true;
        } else {
            *eof = true;
            return false;
        }
    }
}

static void ws_consume(Buf *rx, size_t n) {
    if (n >= rx->len) { rx->len = 0; return; }
    memmove(rx->p, rx->p + n, rx->len - n);
    rx->len -= n;
}

static bool ws_parse_frames(BMWs *q, CURL *easy, curl_socket_t sockfd, Buf *rx, Buf *frag, bool *in_frag, bool *closed) {
    while (rx->len >= 2) {
        uint8_t b0 = rx->p[0], b1 = rx->p[1];
        bool fin = (b0 & 0x80u) != 0;
        uint8_t rsv = (b0 >> 4) & 0x07u;
        uint8_t op = b0 & 0x0Fu;
        bool masked = (b1 & 0x80u) != 0;
        uint64_t plen = b1 & 0x7Fu;
        size_t off = 2;

        if (rsv != 0 || masked) return false;
        if (plen == 126) {
            if (rx->len < 4) return true;
            plen = ((uint64_t)rx->p[2] << 8) | rx->p[3];
            off = 4;
        } else if (plen == 127) {
            if (rx->len < 10) return true;
            if (rx->p[2] & 0x80u) return false;
            plen = 0;
            for (int i = 0; i < 8; i++) plen = (plen << 8) | rx->p[2 + i];
            off = 10;
        }
        if (plen > BM_MAX_WS_MSG) return false;
        if (op >= 8 && (!fin || plen > 125)) return false;
        if (rx->len < off + plen) return true;

        const uint8_t *payload = rx->p + off;
        ws_mark_heard(q);

        if (op == 0x8) {
            // Reply with close frame best-effort, then end.
            (void)ws_send_frame(easy, sockfd, q, 0x8, payload, (size_t)plen);
            ws_consume(rx, off + (size_t)plen);
            *closed = true;
            return true;
        } else if (op == 0x9) {
            if (!ws_send_frame(easy, sockfd, q, 0xA, payload, (size_t)plen)) return false;
        } else if (op == 0xA) {
            // Pong: heard_ms already updated.
        } else if (op == 0x1 || op == 0x2 || op == 0x0) {
            if (op == 0x0) {
                if (!*in_frag) return false;
            } else {
                if (*in_frag) return false;
                frag->len = 0;
                *in_frag = true;
            }
            if (frag->len + plen > BM_MAX_WS_MSG) return false;
            if (!buf_push(frag, payload, (size_t)plen)) return false;
            if (fin) {
                MsgNode *m = calloc(1, sizeof(MsgNode));
                if (!m) return false;
                if (frag->len > 0) {
                    m->data = malloc(frag->len);
                    if (!m->data) { free(m); return false; }
                    memcpy(m->data, frag->p, frag->len);
                }
                m->len = frag->len;
                frag->len = 0;
                *in_frag = false;
                pthread_mutex_lock(&q->mu);
                q_push(&q->rx_msgs, m);
                pthread_mutex_unlock(&q->mu);
            }
        } else {
            return false;
        }
        ws_consume(rx, off + (size_t)plen);
    }
    return true;
}

static void *ws_thread(void *arg) {
    BMWs *q = arg;
    CURL *easy = curl_easy_init();
    Buf rx = {0}, frag = {0};
    bool in_frag = false, closed = false;
    curl_socket_t sockfd = CURL_SOCKET_BAD;

    if (!easy) { ws_mark_done(q); return NULL; }

    curl_easy_setopt(easy, CURLOPT_URL, q->http_url);
    curl_easy_setopt(easy, CURLOPT_CONNECT_ONLY, 1L);
    curl_easy_setopt(easy, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
    curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS, 15000L);
    // Tunnel ws:// through HTTP proxies as well so Upgrade reaches the origin untouched.
    curl_easy_setopt(easy, CURLOPT_HTTPPROXYTUNNEL, 1L);
    curl_easy_setopt(easy, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(easy, CURLOPT_XFERINFOFUNCTION, ws_xfer_cb);
    curl_easy_setopt(easy, CURLOPT_XFERINFODATA, q);
    apply_proxy_env(easy, q->is_secure);

    if (curl_easy_perform(easy) != CURLE_OK || atomic_load(&q->cancel)) goto out;
    if (curl_easy_getinfo(easy, CURLINFO_ACTIVESOCKET, &sockfd) != CURLE_OK || sockfd == CURL_SOCKET_BAD) goto out;

    // RFC 6455 HTTP/1.1 Upgrade handshake.
    uint8_t key_raw[16];
    fill_random(key_raw, sizeof(key_raw));
    char sec_key[32];
    b64_encode(key_raw, sizeof(key_raw), sec_key);

    Sha1 sha;
    sha1_init(&sha);
    sha1_update(&sha, sec_key, strlen(sec_key));
    sha1_update(&sha, BM_WS_GUID, strlen(BM_WS_GUID));
    uint8_t digest[20];
    sha1_final(&sha, digest);
    char expected_accept[32];
    b64_encode(digest, sizeof(digest), expected_accept);

    size_t req_cap = strlen(q->target) + strlen(q->host_hdr) + 256;
    char *req = malloc(req_cap);
    if (!req) goto out;
    int req_len = snprintf(req, req_cap,
        "GET %s HTTP/1.1\r\n"
        "Host: %s\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: %s\r\n"
        "Sec-WebSocket-Version: 13\r\n"
        "\r\n",
        q->target, q->host_hdr, sec_key);
    bool sent_ok = req_len > 0 && ws_send_raw(easy, sockfd, q, (const uint8_t *)req, (size_t)req_len);
    free(req);
    if (!sent_ok) goto out;

    // Wait for end of HTTP Upgrade response headers.
    int64_t deadline = now_mono_ms() + 15000;
    size_t hdr_end = 0;
    while (!atomic_load(&q->cancel)) {
        bool eof = false;
        if (!ws_drain_rx(easy, &rx, &eof) || eof) goto out;
        for (size_t i = 0; i + 4 <= rx.len; i++) {
            if (memcmp(rx.p + i, "\r\n\r\n", 4) == 0) { hdr_end = i + 4; break; }
        }
        if (hdr_end) break;
        if (rx.len > BM_WS_HDR_MAX) goto out;
        if (now_mono_ms() >= deadline) goto out;
        struct pollfd pfds[2] = {
            { .fd = sockfd, .events = POLLIN },
            { .fd = q->wake_fd[0], .events = POLLIN },
        };
        poll(pfds, 2, 25);
        ws_drain_wake(q);
    }
    if (!hdr_end || atomic_load(&q->cancel)) goto out;

    const char *hdrs = (const char *)rx.p;
    bool status_ok = (hdr_end >= 12 && (memcmp(hdrs, "HTTP/1.1 101", 12) == 0 || memcmp(hdrs, "HTTP/1.0 101", 12) == 0));
    bool upg_ok = ws_header_contains_token(hdrs, hdr_end, "Upgrade", "websocket");
    bool conn_ok = ws_header_contains_token(hdrs, hdr_end, "Connection", "upgrade");
    bool acc_ok = ws_header_equals(hdrs, hdr_end, "Sec-WebSocket-Accept", expected_accept);
    if (!status_ok || !upg_ok || !conn_ok || !acc_ok) goto out;

    ws_consume(&rx, hdr_end);
    ws_mark_heard(q);

    while (!closed && !atomic_load(&q->cancel)) {
        // Parse any bytes already buffered (including trailing bytes after 101 or SSL_pending).
        if (rx.len > 0 && !ws_parse_frames(q, easy, sockfd, &rx, &frag, &in_frag, &closed)) break;
        if (closed) break;

        // Flush queued outgoing frames.
        for (;;) {
            pthread_mutex_lock(&q->mu);
            MsgNode *tx = q_pop(&q->tx_msgs);
            pthread_mutex_unlock(&q->mu);
            if (!tx) break;
            bool ok = ws_send_frame(easy, sockfd, q, tx->opcode, tx->data, tx->len);
            free(tx->data);
            free(tx);
            if (!ok) { closed = true; break; }
        }
        if (closed || atomic_load(&q->cancel)) break;

        // Read before polling so OpenSSL's internal buffer cannot stall poll().
        bool eof = false;
        if (!ws_drain_rx(easy, &rx, &eof)) break;
        if (eof) break;
        if (rx.len > 0) continue;

        struct pollfd pfds[2] = {
            { .fd = sockfd, .events = POLLIN },
            { .fd = q->wake_fd[0], .events = POLLIN },
        };
        poll(pfds, 2, 50);
        ws_drain_wake(q);
    }

    if (atomic_load(&q->cancel) && !closed) {
        uint8_t going_away[2] = { 0x03, 0xE9 }; // 1001 Going Away
        (void)ws_send_frame(easy, sockfd, q, 0x8, going_away, 2);
    }

out:
    buf_free(&rx);
    buf_free(&frag);
    curl_easy_cleanup(easy);
    ws_mark_done(q);
    return NULL;
}

static bool parse_ws_url(const char *url, char **http_url, char **host_hdr, char **target, bool *is_secure) {
    bool wss = false;
    const char *rest = NULL;
    if (strncasecmp(url, "wss://", 6) == 0) { wss = true; rest = url + 6; }
    else if (strncasecmp(url, "ws://", 5) == 0) { wss = false; rest = url + 5; }
    else return false;
    if (rest[0] == '\0' || rest[0] == '/' || rest[0] == '?' || rest[0] == '#' || rest[0] == ':') return false;

    const char *pfx = wss ? "https://" : "http://";
    size_t tmp_cap = strlen(pfx) + strlen(rest) + 1;
    char *tmp_url = malloc(tmp_cap);
    if (!tmp_url) return false;
    snprintf(tmp_url, tmp_cap, "%s%s", pfx, rest);

    CURLU *u = curl_url();
    if (!u) { free(tmp_url); return false; }
    if (curl_url_set(u, CURLUPART_URL, tmp_url, 0) != CURLUE_OK) {
        curl_url_cleanup(u);
        free(tmp_url);
        return false;
    }
    free(tmp_url);

    char *host = NULL, *port = NULL, *path = NULL, *query = NULL;
    bool ok = false;
    if (curl_url_get(u, CURLUPART_HOST, &host, 0) != CURLUE_OK || !host || !host[0]) goto done;

    curl_url_get(u, CURLUPART_PORT, &port, 0);
    curl_url_get(u, CURLUPART_PATH, &path, 0);
    curl_url_get(u, CURLUPART_QUERY, &query, 0);

    bool is_ipv6 = strchr(host, ':') != NULL;
    bool custom_port = port && port[0] != '\0' &&
                       !(wss && strcmp(port, "443") == 0) &&
                       !(!wss && strcmp(port, "80") == 0);
    size_t hcap = strlen(host) + (port ? strlen(port) : 0) + 8;
    *host_hdr = malloc(hcap);
    if (!*host_hdr) goto done;
    if (custom_port) {
        snprintf(*host_hdr, hcap, is_ipv6 ? "[%s]:%s" : "%s:%s", host, port);
    } else {
        snprintf(*host_hdr, hcap, is_ipv6 ? "[%s]" : "%s", host);
    }

    const char *p = (path && path[0]) ? path : "/";
    size_t tcap = strlen(p) + (query ? strlen(query) + 2 : 1);
    *target = malloc(tcap);
    if (!*target) goto done;
    if (query && query[0]) snprintf(*target, tcap, "%s?%s", p, query);
    else snprintf(*target, tcap, "%s", p);

    char *converted = NULL;
    if (curl_url_get(u, CURLUPART_URL, &converted, 0) != CURLUE_OK || !converted) goto done;
    *http_url = strdup(converted);
    curl_free(converted);
    *is_secure = wss;
    ok = (*http_url != NULL);

done:
    if (host) curl_free(host);
    if (port) curl_free(port);
    if (path) curl_free(path);
    if (query) curl_free(query);
    curl_url_cleanup(u);
    return ok;
}

uint64_t bm_ws_start(const uint8_t *url, size_t un) {
    pthread_once(&curl_once, init_curl);
    if (!url || un == 0 || has_nul_or_ctl(url, un, false)) return 0;
    char *url_s = dup_bytes(url, un);
    if (!url_s) return 0;

    BMWs *q = calloc(1, sizeof(BMWs));
    if (!q) { free(url_s); return 0; }
    q->wake_fd[0] = q->wake_fd[1] = -1;
    pthread_mutex_init(&q->mu, NULL);
    q->heard_ms = now_mono_ms();

    bool ok = parse_ws_url(url_s, &q->http_url, &q->host_hdr, &q->target, &q->is_secure);
    free(url_s);
    if (!ok) goto fail;
    if (pipe2(q->wake_fd, O_NONBLOCK | O_CLOEXEC) != 0) goto fail;
    if (pthread_create(&q->th, NULL, ws_thread, q) != 0) goto fail;
    q->th_started = true;
    return (uint64_t)(uintptr_t)q;

fail:
    if (q->wake_fd[0] >= 0) close(q->wake_fd[0]);
    if (q->wake_fd[1] >= 0) close(q->wake_fd[1]);
    free(q->http_url);
    free(q->host_hdr);
    free(q->target);
    pthread_mutex_destroy(&q->mu);
    free(q);
    return 0;
}

int64_t bm_ws_size(uint64_t h) {
    if (!h) return -2;
    BMWs *q = (BMWs *)(uintptr_t)h;
    pthread_mutex_lock(&q->mu);
    int64_t n = q->rx_msgs.head ? (int64_t)q->rx_msgs.head->len : (q->done ? -2 : -1);
    pthread_mutex_unlock(&q->mu);
    return n;
}

size_t bm_ws_take(uint64_t h, uint8_t *out, size_t cap) {
    if (!h || !out) return 0;
    BMWs *q = (BMWs *)(uintptr_t)h;
    pthread_mutex_lock(&q->mu);
    MsgNode *m = q_pop(&q->rx_msgs);
    pthread_mutex_unlock(&q->mu);
    if (!m) return 0;
    size_t n = m->len < cap ? m->len : cap;
    if (n > 0) memcpy(out, m->data, n);
    free(m->data);
    free(m);
    return n;
}

static void ws_queue_tx(uint64_t h, uint8_t opcode, const uint8_t *p, size_t n) {
    if (!h) return;
    BMWs *q = (BMWs *)(uintptr_t)h;
    MsgNode *m = calloc(1, sizeof(MsgNode));
    if (!m) return;
    if (n > 0 && p) {
        m->data = malloc(n);
        if (!m->data) { free(m); return; }
        memcpy(m->data, p, n);
    }
    m->len = n;
    m->opcode = opcode;
    pthread_mutex_lock(&q->mu);
    if (!q->done) q_push(&q->tx_msgs, m);
    else { free(m->data); free(m); m = NULL; }
    pthread_mutex_unlock(&q->mu);
    if (m) ws_wake(q);
}

void bm_ws_send(uint64_t h, const uint8_t *p, size_t n) {
    ws_queue_tx(h, 0x1, p, n);
}

int64_t bm_ws_ping(uint64_t h, int32_t send) {
    if (!h) return -1;
    if (send) ws_queue_tx(h, 0x9, NULL, 0);
    BMWs *q = (BMWs *)(uintptr_t)h;
    pthread_mutex_lock(&q->mu);
    int64_t ms = now_mono_ms() - q->heard_ms;
    pthread_mutex_unlock(&q->mu);
    return ms < 0 ? 0 : ms;
}

void bm_ws_drop(uint64_t h) {
    if (!h) return;
    BMWs *q = (BMWs *)(uintptr_t)h;
    atomic_store(&q->cancel, true);
    ws_wake(q);
    if (q->th_started) pthread_join(q->th, NULL);
    q_clear(&q->rx_msgs);
    q_clear(&q->tx_msgs);
    if (q->wake_fd[0] >= 0) close(q->wake_fd[0]);
    if (q->wake_fd[1] >= 0) close(q->wake_fd[1]);
    free(q->http_url);
    free(q->host_hdr);
    free(q->target);
    pthread_mutex_destroy(&q->mu);
    free(q);
}

// ---- Vault: libsecret-1 with mode-0600 XDG file fallback

static const SecretSchema bm_vault_schema = {
    .name = "com.bloodify.vault",
    .flags = SECRET_SCHEMA_NONE,
    .attributes = {
        { "service", SECRET_SCHEMA_ATTRIBUTE_STRING },
        { "account", SECRET_SCHEMA_ATTRIBUTE_STRING },
        { NULL, 0 },
    },
};

static _Atomic uint64_t vault_tmp_seq = 0;

static bool mkdir_p_mode(const char *path, mode_t mode) {
    char *copy = strdup(path);
    if (!copy) return false;
    size_t len = strlen(copy);
    while (len > 1 && copy[len - 1] == '/') copy[--len] = '\0';
    for (char *p = copy + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(copy, mode) != 0 && errno != EEXIST) { free(copy); return false; }
            *p = '/';
        }
    }
    if (mkdir(copy, mode) != 0 && errno != EEXIST) { free(copy); return false; }
    free(copy);
    return true;
}

static bool vault_dir_path(char *out, size_t cap) {
    const char *xdg = getenv("XDG_DATA_HOME");
    if (xdg && xdg[0] != '\0') {
        int r = snprintf(out, cap, "%s/bloodify/vault", xdg);
        return r > 0 && (size_t)r < cap;
    }
    const char *home = getenv("HOME");
    if (home && home[0] != '\0') {
        int r = snprintf(out, cap, "%s/.local/share/bloodify/vault", home);
        return r > 0 && (size_t)r < cap;
    }
    return false;
}

static bool vault_file_path(const char *dir, const uint8_t *s, size_t sn, const uint8_t *a, size_t an,
                            char *out, size_t cap) {
    Sha1 sha;
    sha1_init(&sha);
    if (sn && s) sha1_update(&sha, s, sn);
    uint8_t sep = 0;
    sha1_update(&sha, &sep, 1);
    if (an && a) sha1_update(&sha, a, an);
    uint8_t digest[20];
    sha1_final(&sha, digest);
    char hex[41];
    static const char H[] = "0123456789abcdef";
    for (int i = 0; i < 20; i++) {
        hex[i * 2]     = H[digest[i] >> 4];
        hex[i * 2 + 1] = H[digest[i] & 0xF];
    }
    hex[40] = '\0';
    int r = snprintf(out, cap, "%s/%s.key", dir, hex);
    return r > 0 && (size_t)r < cap;
}

static bool write_all_fd(int fd, const uint8_t *data, size_t n) {
    size_t done = 0;
    while (done < n) {
        ssize_t k = write(fd, data + done, n - done);
        if (k < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (k == 0) return false;
        done += (size_t)k;
    }
    return true;
}

static int32_t vault_file_set(const uint8_t *s, size_t sn, const uint8_t *a, size_t an, const uint8_t *d, size_t dn) {
    char dir[PATH_MAX], path[PATH_MAX], tmp[PATH_MAX];
    if (!vault_dir_path(dir, sizeof(dir))) return -ENOENT;
    if (!mkdir_p_mode(dir, 0700)) return -errno;
    (void)chmod(dir, 0700);
    if (!vault_file_path(dir, s, sn, a, an, path, sizeof(path))) return -ENAMETOOLONG;

    uint64_t seq = atomic_fetch_add(&vault_tmp_seq, 1);
    int r = snprintf(tmp, sizeof(tmp), "%s/.tmp.%ld.%llu", dir, (long)getpid(), (unsigned long long)seq);
    if (r <= 0 || (size_t)r >= sizeof(tmp)) return -ENAMETOOLONG;

    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return -errno;
    if (fchmod(fd, 0600) != 0) { int e = errno; close(fd); unlink(tmp); return -e; }
    bool ok = write_all_fd(fd, d, dn) && fsync(fd) == 0;
    int e = ok ? 0 : (errno ? errno : EIO);
    if (close(fd) != 0 && ok) { ok = false; e = errno; }
    if (!ok) { unlink(tmp); return -e; }
    if (rename(tmp, path) != 0) { e = errno; unlink(tmp); return -e; }
    return 0;
}

static int32_t vault_file_get(const uint8_t *s, size_t sn, const uint8_t *a, size_t an, uint8_t *out, size_t cap, uint64_t *n) {
    char dir[PATH_MAX], path[PATH_MAX];
    if (!vault_dir_path(dir, sizeof(dir))) return BM_KEY_NOT_FOUND;
    if (!vault_file_path(dir, s, sn, a, an, path, sizeof(path))) return -ENAMETOOLONG;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return errno == ENOENT ? BM_KEY_NOT_FOUND : -errno;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) { close(fd); return BM_KEY_NOT_FOUND; }
    if ((uint64_t)st.st_size > cap) { close(fd); return BM_KEY_BUF_SMALL; }
    size_t want = (size_t)st.st_size;
    size_t got = 0;
    while (got < want) {
        ssize_t k = read(fd, out + got, want - got);
        if (k < 0) {
            if (errno == EINTR) continue;
            int e = errno; close(fd); return -e;
        }
        if (k == 0) break;
        got += (size_t)k;
    }
    close(fd);
    *n = (uint64_t)got;
    return 0;
}

static int32_t vault_file_delete(const uint8_t *s, size_t sn, const uint8_t *a, size_t an) {
    char dir[PATH_MAX], path[PATH_MAX];
    if (!vault_dir_path(dir, sizeof(dir))) return BM_KEY_NOT_FOUND;
    if (!vault_file_path(dir, s, sn, a, an, path, sizeof(path))) return -ENAMETOOLONG;
    if (unlink(path) != 0) return errno == ENOENT ? BM_KEY_NOT_FOUND : -errno;
    return 0;
}

int32_t bm_key_set(const uint8_t *s, size_t sn, const uint8_t *a, size_t an,
                   const uint8_t *d, size_t dn, int32_t quiet) {
    (void)quiet;
    char *svc = dup_bytes(s, sn);
    char *acc = dup_bytes(a, an);
    if (!svc || !acc) { free(svc); free(acc); return -ENOMEM; }

    // libsecret stores UTF-8 strings; base64-encode arbitrary binary secrets with a "b64:" prefix.
    size_t enc_cap = 4 + ((dn + 2) / 3) * 4 + 1;
    char *enc = malloc(enc_cap);
    if (!enc) { free(svc); free(acc); return -ENOMEM; }
    memcpy(enc, "b64:", 4);
    b64_encode(d, dn, enc + 4);

    GError *err = NULL;
    gboolean ok = secret_password_store_sync(&bm_vault_schema, SECRET_COLLECTION_DEFAULT,
                                             svc, enc, NULL, &err,
                                             "service", svc, "account", acc, NULL);
    memset(enc, 0, enc_cap);
    free(enc);
    free(svc);
    free(acc);

    if (ok) {
        // Drop any stale fallback copy so delete/update stays consistent.
        (void)vault_file_delete(s, sn, a, an);
        return 0;
    }
    if (err) g_error_free(err);
    return vault_file_set(s, sn, a, an, d, dn);
}

int32_t bm_key_get(const uint8_t *s, size_t sn, const uint8_t *a, size_t an,
                   uint8_t *out, size_t cap, uint64_t *n, int32_t quiet) {
    (void)quiet;
    char *svc = dup_bytes(s, sn);
    char *acc = dup_bytes(a, an);
    if (!svc || !acc) { free(svc); free(acc); return -ENOMEM; }

    GError *err = NULL;
    gchar *pw = secret_password_lookup_sync(&bm_vault_schema, NULL, &err,
                                            "service", svc, "account", acc, NULL);
    free(svc);
    free(acc);

    if (pw) {
        size_t plen = strlen(pw);
        int32_t rc = 0;
        if (plen >= 4 && memcmp(pw, "b64:", 4) == 0) {
            size_t decoded = 0;
            if (!b64_decode(pw + 4, plen - 4, out, cap, &decoded)) rc = -EIO;
            else *n = (uint64_t)decoded;
        } else {
            if (plen > cap) rc = BM_KEY_BUF_SMALL;
            else { memcpy(out, pw, plen); *n = (uint64_t)plen; }
        }
        secret_password_free(pw);
        return rc;
    }
    if (err) g_error_free(err);
    return vault_file_get(s, sn, a, an, out, cap, n);
}

int32_t bm_key_delete(const uint8_t *s, size_t sn, const uint8_t *a, size_t an, int32_t quiet) {
    (void)quiet;
    char *svc = dup_bytes(s, sn);
    char *acc = dup_bytes(a, an);
    if (!svc || !acc) { free(svc); free(acc); return -ENOMEM; }

    GError *err = NULL;
    gboolean removed = secret_password_clear_sync(&bm_vault_schema, NULL, &err,
                                                  "service", svc, "account", acc, NULL);
    free(svc);
    free(acc);

    bool had_err = (err != NULL);
    if (err) g_error_free(err);
    int32_t frc = vault_file_delete(s, sn, a, an);
    if (removed || frc == 0) return 0;
    if (had_err) return frc;
    return BM_KEY_NOT_FOUND;
}

// ---- OS version

static size_t parse_os_release_key(const char *buf, size_t len, const char *key, uint8_t *out, size_t cap) {
    size_t kn = strlen(key);
    const char *p = buf;
    size_t rem = len;
    while (rem > 0) {
        const char *nl = memchr(p, '\n', rem);
        size_t line_len = nl ? (size_t)(nl - p) : rem;
        if (line_len > kn + 1 && memcmp(p, key, kn) == 0 && p[kn] == '=') {
            size_t vn = line_len - kn - 1;
            char *v = trim_ows((char *)(p + kn + 1), &vn);
            if (vn >= 2 && ((v[0] == '"' && v[vn - 1] == '"') || (v[0] == '\'' && v[vn - 1] == '\''))) {
                v++; vn -= 2;
            }
            if (vn > 0) return copy_out_exact(v, vn, out, cap);
        }
        if (!nl) break;
        p = nl + 1;
        rem -= line_len + 1;
    }
    return 0;
}

// The kernel's version, a space, and the system's: "6.8.0 24.04".
size_t bm_os_version(uint8_t *out, size_t cap) {
    struct utsname u;
    char text[4096] = "", version[32] = "0", all[128];
    if (!out || !cap || uname(&u)) return 0;
    int fd = open("/etc/os-release", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        ssize_t n = read(fd, text, sizeof text - 1);
        close(fd);
        size_t r = n > 0 ? parse_os_release_key(text, (size_t)n, "VERSION_ID", (uint8_t *)version, sizeof version - 1) : 0;
        if (r) version[r] = 0;
    }
    int n = snprintf(all, sizeof all, "%.64s %s", u.release, version);
    size_t k = n < 0 ? 0 : (size_t)n < cap ? (size_t)n : cap;
    memcpy(out, all, k);
    return k;
}

// ---- Disk cache (40 lowercase hex digits + .song/.fact/.temp), background serial writer + LRU eviction

typedef struct {
    _Atomic int refs;
    int fd;
    char *folder;
    char *name;
    uint64_t most;
    uint64_t own; // updated on the disk worker thread
    _Atomic int64_t waiting;
    _Atomic bool refused;
} BMFile;

static void file_unref(BMFile *f) {
    if (atomic_fetch_sub(&f->refs, 1) == 1) {
        if (f->fd >= 0) close(f->fd);
        free(f->folder);
        free(f->name);
        free(f);
    }
}

static bool is_ours(const char *n) {
    return strlen(n) == 45 && strspn(n, "0123456789abcdef") == 40 &&
           (!strcmp(n + 40, ".song") || !strcmp(n + 40, ".fact") || !strcmp(n + 40, ".temp"));
}

typedef struct { char name[46]; uint64_t size; struct timespec used; } Kept;

static int cmp_older(const void *a, const void *b) {
    const Kept *x = a, *y = b;
    if (x->used.tv_sec != y->used.tv_sec) return x->used.tv_sec < y->used.tv_sec ? -1 : 1;
    return x->used.tv_nsec < y->used.tv_nsec ? -1 : x->used.tv_nsec > y->used.tv_nsec;
}

static uint64_t file_cost(const struct stat *s) {
    uint64_t blk = (uint64_t)s->st_blocks * 512u;
    uint64_t sz = (uint64_t)s->st_size;
    return blk > sz ? blk : sz;
}

static uint64_t look_folder(const char *folder, uint64_t most, const char *spare, uint64_t own) {
    DIR *d = opendir(folder);
    if (!d) return 0;
    Kept *all = NULL;
    size_t n = 0, room = 0;
    uint64_t sum = 0;
    for (struct dirent *e; (e = readdir(d)) != NULL;) {
        struct stat s;
        if (!is_ours(e->d_name) || fstatat(dirfd(d), e->d_name, &s, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(s.st_mode))
            continue;
        if (n == room) {
            size_t nroom = room * 2 + 64;
            Kept *more = realloc(all, nroom * sizeof(Kept));
            if (!more) break;
            all = more;
            room = nroom;
        }
        strcpy(all[n].name, e->d_name);
        all[n].size = (spare && strcmp(spare, e->d_name) == 0) ? own : file_cost(&s);
        all[n].used = s.st_mtim;
        sum += all[n++].size;
    }
    if (sum > most) {
        qsort(all, n, sizeof(Kept), cmp_older);
        for (size_t i = 0; i < n && sum > most; i++) {
            if (spare && strcmp(spare, all[i].name) == 0) continue;
            if (unlinkat(dirfd(d), all[i].name, 0) == 0) sum -= all[i].size;
        }
    }
    free(all);
    closedir(d);
    return sum;
}

static bool put_all_at(int fd, const uint8_t *data, size_t n, uint64_t at) {
    size_t done = 0;
    while (done < n) {
        ssize_t k = pwrite(fd, data + done, n - done, (off_t)(at + done));
        if (k < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (k == 0) return false;
        done += (size_t)k;
    }
    return true;
}

typedef enum { JOB_PUT, JOB_NOTE_PUT, JOB_CLEAR } DiskJobKind;

typedef struct DiskJob {
    DiskJobKind kind;
    BMFile *file;
    uint64_t at, mark_at;
    uint8_t *data, *mark;
    size_t data_len, mark_len;
    char *folder, *name;
    bool *cleared;
    pthread_mutex_t *clear_mu;
    pthread_cond_t *clear_cond;
    struct DiskJob *next;
} DiskJob;

static pthread_once_t disk_once = PTHREAD_ONCE_INIT;
static pthread_mutex_t disk_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t disk_cond = PTHREAD_COND_INITIALIZER;
static DiskJob *disk_head = NULL, *disk_tail = NULL;
static char *disk_last_folder = NULL;
static uint64_t disk_used = 0, disk_since = 0;
static _Atomic uint64_t disk_temp_seq = 0;

static void *disk_worker(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&disk_mu);
        while (!disk_head) pthread_cond_wait(&disk_cond, &disk_mu);
        DiskJob *j = disk_head;
        disk_head = j->next;
        if (!disk_head) disk_tail = NULL;
        pthread_mutex_unlock(&disk_mu);

        if (j->kind == JOB_PUT) {
            BMFile *f = j->file;
            uint64_t margin = f->most / 8 < (8u << 20) ? f->most / 8 : (8u << 20);
            uint64_t end_aligned = (j->at + j->data_len + 16383u) / 16384u * 16384u;
            uint64_t own = f->own > end_aligned ? f->own : end_aligned;
            uint64_t more = own - f->own;
            uint64_t limit = f->most > margin ? f->most - margin : 0;

            if (!atomic_load(&f->refused) &&
                (!disk_last_folder || strcmp(disk_last_folder, f->folder) != 0 ||
                 disk_since >= (4u << 20) || disk_used + more > limit)) {
                uint64_t all = look_folder(f->folder, limit, f->name, own);
                disk_used = all > more ? all - more : 0;
                disk_since = 0;
                free(disk_last_folder);
                disk_last_folder = strdup(f->folder);
                struct statvfs vfs;
                struct stat here;
                bool low = fstat(f->fd, &here) != 0 || here.st_nlink == 0 ||
                           fstatvfs(f->fd, &vfs) != 0 ||
                           (uint64_t)vfs.f_bavail * (uint64_t)vfs.f_frsize < 500000000ULL;
                if (low || disk_used + more > limit) atomic_store(&f->refused, true);
            }
            if (!atomic_load(&f->refused)) {
                if (put_all_at(f->fd, j->data, j->data_len, j->at) &&
                    put_all_at(f->fd, j->mark, j->mark_len, j->mark_at)) {
                    disk_used += more;
                    f->own = own;
                    disk_since += j->data_len;
                } else {
                    atomic_store(&f->refused, true);
                }
            }
            atomic_fetch_sub(&f->waiting, (int64_t)j->data_len);
            file_unref(f);
            free(j->data);
            free(j->mark);
        } else if (j->kind == JOB_NOTE_PUT) {
            if (mkdir_p_mode(j->folder, 0700)) {
                uint64_t seq = atomic_fetch_add(&disk_temp_seq, 1);
                char half_name[46];
                snprintf(half_name, sizeof(half_name), "%024llx%016llx.temp",
                         (unsigned long long)getpid(), (unsigned long long)seq);
                char half_path[PATH_MAX], to_path[PATH_MAX];
                if (snprintf(half_path, sizeof(half_path), "%s/%s", j->folder, half_name) < (int)sizeof(half_path) &&
                    snprintf(to_path, sizeof(to_path), "%s/%s", j->folder, j->name) < (int)sizeof(to_path)) {
                    int fd = open(half_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
                    if (fd >= 0) {
                        bool whole = put_all_at(fd, j->data, j->data_len, 0);
                        close(fd);
                        if (!whole || rename(half_path, to_path) != 0) unlink(half_path);
                    }
                }
            }
            free(j->folder);
            free(j->name);
            free(j->data);
        } else if (j->kind == JOB_CLEAR) {
            look_folder(j->folder, 0, NULL, 0);
            free(disk_last_folder);
            disk_last_folder = NULL;
            disk_used = 0;
            disk_since = 0;
            free(j->folder);
            pthread_mutex_lock(j->clear_mu);
            *j->cleared = true;
            pthread_cond_broadcast(j->clear_cond);
            pthread_mutex_unlock(j->clear_mu);
        }
        free(j);
    }
    return NULL;
}

static void start_disk_worker(void) {
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_create(&th, &attr, disk_worker, NULL);
    pthread_attr_destroy(&attr);
}

static void disk_enqueue(DiskJob *j) {
    pthread_once(&disk_once, start_disk_worker);
    j->next = NULL;
    pthread_mutex_lock(&disk_mu);
    if (disk_tail) disk_tail->next = j; else disk_head = j;
    disk_tail = j;
    pthread_cond_signal(&disk_cond);
    pthread_mutex_unlock(&disk_mu);
}

uint64_t bm_disk_open(const uint8_t *folder, size_t fn, const uint8_t *name, size_t nn, uint64_t most, int32_t afresh) {
    if (!folder || fn == 0 || !name || nn == 0) return 0;
    if (has_nul_or_ctl(folder, fn, false) || has_nul_or_ctl(name, nn, false)) return 0;
    char *f = dup_bytes(folder, fn);
    char *n = dup_bytes(name, nn);
    if (!f || !n || !is_ours(n)) { free(f); free(n); return 0; }
    if (!mkdir_p_mode(f, 0700)) { free(f); free(n); return 0; }

    char path[PATH_MAX];
    int r = snprintf(path, sizeof(path), "%s/%s", f, n);
    if (r <= 0 || (size_t)r >= sizeof(path)) { free(f); free(n); return 0; }
    if (afresh) unlink(path);
    int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) { free(f); free(n); return 0; }
    (void)futimens(fd, NULL);
    struct stat s;
    BMFile *bf = calloc(1, sizeof(BMFile));
    if (!bf) { close(fd); free(f); free(n); return 0; }
    atomic_init(&bf->refs, 1);
    bf->fd = fd;
    bf->folder = f;
    bf->name = n;
    bf->most = most;
    bf->own = fstat(fd, &s) == 0 ? file_cost(&s) : 0;
    return (uint64_t)(uintptr_t)bf;
}

uint64_t bm_disk_length(uint64_t h) {
    if (!h) return 0;
    struct stat s;
    return fstat(((BMFile *)(uintptr_t)h)->fd, &s) == 0 ? (uint64_t)s.st_size : 0;
}

int32_t bm_disk_get(uint64_t h, uint64_t at, uint8_t *out, size_t n) {
    if (!h) return 0;
    BMFile *f = (BMFile *)(uintptr_t)h;
    size_t got = 0;
    while (got < n) {
        ssize_t k = pread(f->fd, out + got, n - got, (off_t)(at + got));
        if (k < 0) {
            if (errno == EINTR) continue;
            return 0;
        }
        if (k == 0) return 0;
        got += (size_t)k;
    }
    return 1;
}

int32_t bm_disk_put(uint64_t h, uint64_t at, const uint8_t *data, size_t n,
                    uint64_t mark_at, const uint8_t *mark, size_t mn) {
    if (!h) return 0;
    BMFile *f = (BMFile *)(uintptr_t)h;
    if (atomic_load(&f->refused) || atomic_load(&f->waiting) > (1 << 20)) return 0;

    DiskJob *j = calloc(1, sizeof(DiskJob));
    if (!j) return 0;
    j->kind = JOB_PUT;
    j->file = f;
    j->at = at;
    j->mark_at = mark_at;
    j->data_len = n;
    j->mark_len = mn;
    if (n > 0) {
        j->data = malloc(n);
        if (!j->data) { free(j); return 0; }
        memcpy(j->data, data, n);
    }
    if (mn > 0) {
        j->mark = malloc(mn);
        if (!j->mark) { free(j->data); free(j); return 0; }
        memcpy(j->mark, mark, mn);
    }
    atomic_fetch_add(&f->refs, 1);
    atomic_fetch_add(&f->waiting, (int64_t)n);
    disk_enqueue(j);
    return 1;
}

int32_t bm_disk_state(uint64_t h) {
    if (!h) return 2;
    BMFile *f = (BMFile *)(uintptr_t)h;
    return atomic_load(&f->waiting) > 0 ? 1 : (atomic_load(&f->refused) ? 2 : 0);
}

void bm_disk_close(uint64_t h) {
    if (!h) return;
    file_unref((BMFile *)(uintptr_t)h);
}

size_t bm_disk_note(const uint8_t *folder, size_t fn, const uint8_t *name, size_t nn, uint8_t *out, size_t cap) {
    if (!folder || fn == 0 || !name || nn == 0 || !out || cap == 0) return 0;
    if (has_nul_or_ctl(folder, fn, false) || has_nul_or_ctl(name, nn, false)) return 0;
    char *f = dup_bytes(folder, fn);
    char *n = dup_bytes(name, nn);
    if (!f || !n || !is_ours(n)) { free(f); free(n); return 0; }
    char path[PATH_MAX];
    int r = snprintf(path, sizeof(path), "%s/%s", f, n);
    free(f);
    free(n);
    if (r <= 0 || (size_t)r >= sizeof(path)) return 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return 0;
    struct stat s;
    size_t got = 0;
    if (fstat(fd, &s) == 0 && S_ISREG(s.st_mode) && s.st_size > 0 && (uint64_t)s.st_size <= cap) {
        ssize_t k = pread(fd, out, (size_t)s.st_size, 0);
        if (k == s.st_size) got = (size_t)k;
        (void)futimens(fd, NULL);
    }
    close(fd);
    return got;
}

void bm_disk_note_put(const uint8_t *folder, size_t fn, const uint8_t *name, size_t nn, const uint8_t *data, size_t n) {
    if (!folder || fn == 0 || !name || nn == 0) return;
    if (has_nul_or_ctl(folder, fn, false) || has_nul_or_ctl(name, nn, false)) return;
    char *f = dup_bytes(folder, fn);
    char *to = dup_bytes(name, nn);
    if (!f || !to || !is_ours(to)) { free(f); free(to); return; }
    DiskJob *j = calloc(1, sizeof(DiskJob));
    if (!j) { free(f); free(to); return; }
    j->kind = JOB_NOTE_PUT;
    j->folder = f;
    j->name = to;
    j->data_len = n;
    if (n > 0 && data) {
        j->data = malloc(n);
        if (!j->data) { free(f); free(to); free(j); return; }
        memcpy(j->data, data, n);
    }
    disk_enqueue(j);
}

uint64_t bm_disk_size(const uint8_t *folder, size_t fn) {
    if (!folder || fn == 0 || has_nul_or_ctl(folder, fn, false)) return 0;
    char *f = dup_bytes(folder, fn);
    if (!f) return 0;
    uint64_t s = look_folder(f, UINT64_MAX, NULL, 0);
    free(f);
    return s;
}

void bm_disk_clear(const uint8_t *folder, size_t fn) {
    if (!folder || fn == 0 || has_nul_or_ctl(folder, fn, false)) return;
    char *f = dup_bytes(folder, fn);
    if (!f) return;
    bool cleared = false;
    pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
    DiskJob *j = calloc(1, sizeof(DiskJob));
    if (!j) { free(f); return; }
    j->kind = JOB_CLEAR;
    j->folder = f;
    j->cleared = &cleared;
    j->clear_mu = &mu;
    j->clear_cond = &cond;
    disk_enqueue(j);
    pthread_mutex_lock(&mu);
    while (!cleared) pthread_cond_wait(&cond, &mu);
    pthread_mutex_unlock(&mu);
    pthread_cond_destroy(&cond);
    pthread_mutex_destroy(&mu);
}

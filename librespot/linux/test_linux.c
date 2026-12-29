// Standalone C smoke test for librespot/linux/linux.c.
#define _GNU_SOURCE

#include <arpa/inet.h>
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

extern uint64_t bm_http_start(const uint8_t *method, size_t mn, const uint8_t *url, size_t un,
                              const uint8_t *headers, size_t hn, const uint8_t *body, size_t bn,
                              uint32_t timeout_ms, int32_t gentle);
extern int64_t bm_http_under_way(void);
extern int32_t bm_http_state(uint64_t h);
extern int32_t bm_http_status(uint64_t h);
extern size_t bm_http_header(uint64_t h, const uint8_t *name, size_t nn, uint8_t *out, size_t cap);
extern size_t bm_http_why(uint64_t h, uint8_t *out, size_t cap);
extern size_t bm_http_take(uint64_t h, uint8_t *out, size_t cap);
extern void bm_http_wait(uint64_t h, uint32_t ms);
extern void bm_http_drop(uint64_t h);

extern uint64_t bm_ws_start(const uint8_t *url, size_t un);
extern int64_t bm_ws_size(uint64_t h);
extern size_t bm_ws_take(uint64_t h, uint8_t *out, size_t cap);
extern void bm_ws_send(uint64_t h, const uint8_t *p, size_t n);
extern int64_t bm_ws_ping(uint64_t h, int32_t send);
extern void bm_ws_drop(uint64_t h);

extern int32_t bm_key_set(const uint8_t *s, size_t sn, const uint8_t *a, size_t an,
                          const uint8_t *d, size_t dn, int32_t quiet);
extern int32_t bm_key_get(const uint8_t *s, size_t sn, const uint8_t *a, size_t an,
                          uint8_t *out, size_t cap, uint64_t *n, int32_t quiet);
extern int32_t bm_key_delete(const uint8_t *s, size_t sn, const uint8_t *a, size_t an, int32_t quiet);

extern uint64_t bm_disk_open(const uint8_t *folder, size_t fn, const uint8_t *name, size_t nn,
                             uint64_t most, int32_t afresh);
extern uint64_t bm_disk_length(uint64_t h);
extern int32_t bm_disk_get(uint64_t h, uint64_t at, uint8_t *out, size_t n);
extern int32_t bm_disk_put(uint64_t h, uint64_t at, const uint8_t *data, size_t n,
                           uint64_t mark_at, const uint8_t *mark, size_t mn);
extern int32_t bm_disk_state(uint64_t h);
extern void bm_disk_close(uint64_t h);
extern size_t bm_disk_note(const uint8_t *folder, size_t fn, const uint8_t *name, size_t nn,
                           uint8_t *out, size_t cap);
extern void bm_disk_note_put(const uint8_t *folder, size_t fn, const uint8_t *name, size_t nn,
                             const uint8_t *data, size_t n);
extern uint64_t bm_disk_size(const uint8_t *folder, size_t fn);
extern void bm_disk_clear(const uint8_t *folder, size_t fn);
extern size_t bm_os_version(uint8_t *out, size_t cap);

// Minimal SHA-1 + Base64 for the test WS server.
typedef struct { uint32_t s[5]; uint64_t c; uint8_t b[64]; } TSha1;
static uint32_t tl(uint32_t x, unsigned n) { return (x << n) | (x >> (32u - n)); }
static void tsha_blk(TSha1 *c, const uint8_t b[64]) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)b[i*4]<<24)|((uint32_t)b[i*4+1]<<16)|((uint32_t)b[i*4+2]<<8)|b[i*4+3];
    for (int i = 16; i < 80; i++) w[i] = tl(w[i-3]^w[i-8]^w[i-14]^w[i-16], 1);
    uint32_t a=c->s[0], b1=c->s[1], c1=c->s[2], d=c->s[3], e=c->s[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20)      { f=(b1&c1)|((~b1)&d); k=0x5A827999u; }
        else if (i < 40) { f=b1^c1^d;           k=0x6ED9EBA1u; }
        else if (i < 60) { f=(b1&c1)|(b1&d)|(c1&d); k=0x8F1BBCDCu; }
        else             { f=b1^c1^d;           k=0xCA62C1D6u; }
        uint32_t t = tl(a,5)+f+e+k+w[i]; e=d; d=c1; c1=tl(b1,30); b1=a; a=t;
    }
    c->s[0]+=a; c->s[1]+=b1; c->s[2]+=c1; c->s[3]+=d; c->s[4]+=e;
}
static void tsha_init(TSha1 *c) {
    c->s[0]=0x67452301u; c->s[1]=0xEFCDAB89u; c->s[2]=0x98BADCFEu; c->s[3]=0x10325476u; c->s[4]=0xC3D2E1F0u; c->c=0;
}
static void tsha_upd(TSha1 *c, const void *d, size_t n) {
    const uint8_t *p = d; size_t idx = (size_t)(c->c & 63u); c->c += n;
    while (n) { size_t k = 64-idx; if (k>n) k=n; memcpy(c->b+idx, p, k); idx+=k; p+=k; n-=k; if (idx==64){tsha_blk(c,c->b); idx=0;} }
}
static void tsha_fin(TSha1 *c, uint8_t out[20]) {
    uint64_t bits = c->c * 8; uint8_t pad = 0x80; tsha_upd(c, &pad, 1); pad = 0;
    while ((c->c & 63u) != 56u) tsha_upd(c, &pad, 1);
    uint8_t lb[8]; for (int i=0;i<8;i++) lb[i]=(uint8_t)(bits>>(56-i*8)); tsha_upd(c, lb, 8);
    for (int i=0;i<5;i++){ out[i*4]=c->s[i]>>24; out[i*4+1]=c->s[i]>>16; out[i*4+2]=c->s[i]>>8; out[i*4+3]=c->s[i]; }
}
static void tb64(const uint8_t *in, size_t n, char *out) {
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t j = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16;
        if (i+1 < n) v |= (uint32_t)in[i+1] << 8;
        if (i+2 < n) v |= (uint32_t)in[i+2];
        out[j++] = T[(v>>18)&63]; out[j++] = T[(v>>12)&63];
        out[j++] = i+1<n ? T[(v>>6)&63] : '='; out[j++] = i+2<n ? T[v&63] : '=';
    }
    out[j] = '\0';
}

static int listen_loopback(uint16_t *port_out) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    assert(fd >= 0);
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK), .sin_port = 0 };
    assert(bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    assert(listen(fd, 8) == 0);
    socklen_t len = sizeof(addr);
    assert(getsockname(fd, (struct sockaddr *)&addr, &len) == 0);
    *port_out = ntohs(addr.sin_port);
    return fd;
}

static bool recv_exact(int fd, uint8_t *buf, size_t n) {
    size_t got = 0;
    while (got < n) {
        ssize_t k = recv(fd, buf + got, n - got, 0);
        if (k <= 0) return false;
        got += (size_t)k;
    }
    return true;
}

static void send_all(int fd, const void *buf, size_t n) {
    const uint8_t *p = buf;
    size_t sent = 0;
    while (sent < n) {
        ssize_t k = send(fd, p + sent, n - sent, 0);
        if (k <= 0) return;
        sent += (size_t)k;
    }
}

static void send_ws_frame_srv(int fd, uint8_t fin_and_op, const void *data, size_t n) {
    uint8_t hdr[10];
    size_t hlen = 0;
    hdr[hlen++] = fin_and_op;
    if (n < 126) hdr[hlen++] = (uint8_t)n;
    else { hdr[hlen++] = 126; hdr[hlen++] = (uint8_t)(n >> 8); hdr[hlen++] = (uint8_t)(n & 0xFF); }
    send_all(fd, hdr, hlen);
    if (n) send_all(fd, data, n);
}

typedef struct { int listen_fd; _Atomic bool stop; bool saw_proxy_req; char last_req[1024]; } HttpSrv;

static void *http_srv_thread(void *arg) {
    HttpSrv *s = arg;
    while (!atomic_load(&s->stop)) {
        struct pollfd pfd = { .fd = s->listen_fd, .events = POLLIN };
        if (poll(&pfd, 1, 50) <= 0) continue;
        int c = accept(s->listen_fd, NULL, NULL);
        if (c < 0) break;
        char req[4096];
        ssize_t n = recv(c, req, sizeof(req) - 1, 0);
        if (n <= 0) { close(c); continue; }
        req[n] = '\0';
        snprintf(s->last_req, sizeof(s->last_req), "%s", req);
        if (strncmp(req, "GET http://example.invalid/proxy-test ", 38) == 0) {
            s->saw_proxy_req = true;
            const char *resp = "HTTP/1.1 200 OK\r\nX-Via: proxy\r\nContent-Length: 5\r\nConnection: close\r\n\r\nPROXY";
            send_all(c, resp, strlen(resp));
        } else if (strncmp(req, "GET /redir ", 11) == 0) {
            const char *resp = "HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1/nope\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            send_all(c, resp, strlen(resp));
        } else if (strncmp(req, "POST /echo ", 11) == 0) {
            const char *b = strstr(req, "\r\n\r\n");
            b = b ? b + 4 : "";
            char hdr[256];
            snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 201 Created\r\nX-Echo: yes\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
                     strlen(b));
            send_all(c, hdr, strlen(hdr));
            send_all(c, b, strlen(b));
        } else {
            const char *h = "HTTP/1.1 200 OK\r\nX-Bloodify-Test: hello\r\nContent-Length: 11\r\nConnection: close\r\n\r\n";
            send_all(c, h, strlen(h));
            send_all(c, "hello ", 6);
            usleep(10000);
            send_all(c, "world", 5);
        }
        close(c);
    }
    return NULL;
}

typedef struct { int listen_fd; bool got_pong; } WsSrv;

static void *ws_srv_thread(void *arg) {
    WsSrv *s = arg;
    int c = accept(s->listen_fd, NULL, NULL);
    if (c < 0) return NULL;
    char req[4096];
    ssize_t n = recv(c, req, sizeof(req) - 1, 0);
    if (n <= 0) { close(c); return NULL; }
    req[n] = '\0';
    const char *kp = strcasestr(req, "Sec-WebSocket-Key:");
    assert(kp != NULL);
    kp += 18;
    while (*kp == ' ' || *kp == '\t') kp++;
    const char *ke = strstr(kp, "\r\n");
    assert(ke != NULL);
    char key[64];
    size_t kl = (size_t)(ke - kp);
    memcpy(key, kp, kl); key[kl] = '\0';

    TSha1 sh; tsha_init(&sh);
    tsha_upd(&sh, key, kl);
    tsha_upd(&sh, "258EAFA5-E914-47DA-95CA-C5AB0DC85B11", 36);
    uint8_t dig[20]; tsha_fin(&sh, dig);
    char acc[64]; tb64(dig, 20, acc);

    char resp[512];
    snprintf(resp, sizeof(resp),
             "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n",
             acc);
    send_all(c, resp, strlen(resp));

    // Also send a server Ping to verify client auto-Pongs.
    send_ws_frame_srv(c, 0x89, "hi", 2);

    bool echoed_text = false;
    bool sent_frag = false;
    for (;;) {
        uint8_t hdr[2];
        if (!recv_exact(c, hdr, 2)) break;
        uint8_t op = hdr[0] & 0x0F;
        bool masked = (hdr[1] & 0x80) != 0;
        assert(masked); // client MUST mask frames
        size_t plen = hdr[1] & 0x7F;
        if (plen == 126) {
            uint8_t ext[2]; if (!recv_exact(c, ext, 2)) break;
            plen = ((size_t)ext[0] << 8) | ext[1];
        }
        uint8_t mask[4];
        if (!recv_exact(c, mask, 4)) break;
        uint8_t *payload = plen ? malloc(plen) : NULL;
        if (plen && !recv_exact(c, payload, plen)) { free(payload); break; }
        for (size_t i = 0; i < plen; i++) payload[i] ^= mask[i & 3];

        if (op == 0x1) {
            send_ws_frame_srv(c, 0x81, payload, plen);
            echoed_text = true;
            if (!sent_frag) {
                send_ws_frame_srv(c, 0x01, "frag-", 5);
                send_ws_frame_srv(c, 0x80, "joined", 6);
                sent_frag = true;
            }
        } else if (op == 0x9) {
            send_ws_frame_srv(c, 0x8A, payload, plen);
            if (echoed_text) {
                free(payload);
                send_ws_frame_srv(c, 0x88, "\x03\xE8", 2);
                break;
            }
        } else if (op == 0xA) {
            if (plen == 2 && memcmp(payload, "hi", 2) == 0) s->got_pong = true;
        } else if (op == 0x8) {
            free(payload);
            break;
        }
        free(payload);
    }
    close(c);
    return NULL;
}

static void test_os_version(void) {
    uint8_t buf[128];
    size_t n = bm_os_version(buf, sizeof(buf));
    assert(n > 0);
    printf("os_version: %.*s\n", (int)n, buf);
}

static void test_vault(void) {
    char tmpdir[] = "/tmp/bloodify-vault-test-XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    setenv("XDG_DATA_HOME", tmpdir, 1);
    // Force fallback mode cleanly in this test process by pointing D-Bus at an invalid socket.
    setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/bloodify-test-bus", 1);

    const uint8_t svc[] = "Bloodify Test";
    const uint8_t acc[] = "spotify";
    uint8_t out[128];
    uint64_t n = 0;

    assert(bm_key_get(svc, sizeof(svc)-1, acc, sizeof(acc)-1, out, sizeof(out), &n, 1) == -25300);

    const uint8_t secret1[] = { 0x00, 0x01, 'a', 'b', 0xff, 0x00, 'z' };
    assert(bm_key_set(svc, sizeof(svc)-1, acc, sizeof(acc)-1, secret1, sizeof(secret1), 1) == 0);
    assert(bm_key_get(svc, sizeof(svc)-1, acc, sizeof(acc)-1, out, sizeof(out), &n, 1) == 0);
    assert(n == sizeof(secret1) && memcmp(out, secret1, n) == 0);

    // Check directory is 0700 and key file is 0600.
    char vdir[512];
    snprintf(vdir, sizeof(vdir), "%s/bloodify/vault", tmpdir);
    struct stat st;
    assert(stat(vdir, &st) == 0 && (st.st_mode & 0777) == 0700);
    DIR *d = opendir(vdir);
    assert(d != NULL);
    int files = 0;
    for (struct dirent *e; (e = readdir(d)) != NULL;) {
        if (e->d_name[0] == '.') continue;
        char fpath[1024];
        snprintf(fpath, sizeof(fpath), "%s/%s", vdir, e->d_name);
        assert(stat(fpath, &st) == 0 && (st.st_mode & 0777) == 0600);
        files++;
    }
    closedir(d);
    assert(files == 1);

    const uint8_t secret2[] = "updated-secret";
    assert(bm_key_set(svc, sizeof(svc)-1, acc, sizeof(acc)-1, secret2, sizeof(secret2)-1, 1) == 0);
    assert(bm_key_get(svc, sizeof(svc)-1, acc, sizeof(acc)-1, out, sizeof(out), &n, 1) == 0);
    assert(n == sizeof(secret2)-1 && memcmp(out, secret2, n) == 0);

    assert(bm_key_delete(svc, sizeof(svc)-1, acc, sizeof(acc)-1, 1) == 0);
    assert(bm_key_get(svc, sizeof(svc)-1, acc, sizeof(acc)-1, out, sizeof(out), &n, 1) == -25300);
    assert(bm_key_delete(svc, sizeof(svc)-1, acc, sizeof(acc)-1, 1) == -25300);
    printf("vault: OK\n");
}

static void wait_disk_idle(uint64_t h) {
    for (int i = 0; i < 200; i++) {
        if (bm_disk_state(h) != 1) return;
        usleep(5000);
    }
}

static void test_disk(void) {
    char tmpdir[] = "/tmp/bloodify-disk-test-XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    const uint8_t *folder = (const uint8_t *)tmpdir;
    size_t flen = strlen(tmpdir);

    // Invalid filename must be rejected.
    const char *bad = "../evil.song";
    assert(bm_disk_open(folder, flen, (const uint8_t *)bad, strlen(bad), 200000, 1) == 0);

    const char *name1 = "0000000000000000000000000000000000000001.song";
    const char *name2 = "0000000000000000000000000000000000000002.song";
    const char *note1 = "0000000000000000000000000000000000000003.fact";

    uint64_t h1 = bm_disk_open(folder, flen, (const uint8_t *)name1, strlen(name1), 65536, 1);
    assert(h1 != 0);
    uint8_t data[20000];
    memset(data, 0x42, sizeof(data));
    const uint8_t mark[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    assert(bm_disk_put(h1, 4096, data, sizeof(data), 0, mark, sizeof(mark)) == 1);
    wait_disk_idle(h1);
    assert(bm_disk_state(h1) == 0);
    assert(bm_disk_length(h1) == 24096);

    uint8_t rbuf[20000], rmark[8];
    assert(bm_disk_get(h1, 4096, rbuf, sizeof(rbuf)) == 1 && memcmp(rbuf, data, sizeof(data)) == 0);
    assert(bm_disk_get(h1, 0, rmark, sizeof(rmark)) == 1 && memcmp(rmark, mark, sizeof(rmark)) == 0);
    bm_disk_close(h1);

    // Backdate file 1 so file 2 triggers LRU eviction of file 1.
    char p1[512];
    snprintf(p1, sizeof(p1), "%s/%s", tmpdir, name1);
    struct timespec ts[2] = { { 1700000000, 0 }, { 1700000000, 0 } };
    assert(utimensat(AT_FDCWD, p1, ts, 0) == 0);

    uint64_t h2 = bm_disk_open(folder, flen, (const uint8_t *)name2, strlen(name2), 40960, 1);
    assert(h2 != 0);
    assert(bm_disk_put(h2, 0, data, sizeof(data), 20000, mark, sizeof(mark)) == 1);
    wait_disk_idle(h2);
    assert(bm_disk_state(h2) == 0);
    bm_disk_close(h2);

    assert(access(p1, F_OK) != 0); // evicted!

    // Note round-trip.
    const uint8_t ndata[] = "hello-fact";
    bm_disk_note_put(folder, flen, (const uint8_t *)note1, strlen(note1), ndata, sizeof(ndata) - 1);
    uint8_t nout[64];
    size_t nlen = 0;
    for (int i = 0; i < 100 && nlen == 0; i++) {
        usleep(5000);
        nlen = bm_disk_note(folder, flen, (const uint8_t *)note1, strlen(note1), nout, sizeof(nout));
    }
    assert(nlen == sizeof(ndata) - 1 && memcmp(nout, ndata, nlen) == 0);
    assert(bm_disk_size(folder, flen) > 0);
    bm_disk_clear(folder, flen);
    assert(bm_disk_size(folder, flen) == 0);
    printf("disk: OK\n");
}

static size_t read_all_http(uint64_t h, uint8_t *out, size_t cap) {
    size_t got = 0;
    for (;;) {
        bm_http_wait(h, 2000);
        size_t n = bm_http_take(h, out + got, cap - got);
        got += n;
        if (bm_http_state(h) != 0) {
            while ((n = bm_http_take(h, out + got, cap - got)) > 0) got += n;
            break;
        }
    }
    return got;
}

static void test_http_and_proxy(void) {
    unsetenv("HTTPS_PROXY"); unsetenv("https_proxy");
    unsetenv("HTTP_PROXY");  unsetenv("http_proxy");
    unsetenv("ALL_PROXY");   unsetenv("all_proxy");
    unsetenv("NO_PROXY");    unsetenv("no_proxy");

    // Invalid URLs return 0.
    assert(bm_http_start((const uint8_t *)"GET", 3, (const uint8_t *)"not-a-url", 9, NULL, 0, NULL, 0, 1000, 0) == 0);
    assert(bm_http_start((const uint8_t *)"GET", 3, (const uint8_t *)"ftp://host/x", 12, NULL, 0, NULL, 0, 1000, 0) == 0);

    uint16_t port = 0;
    HttpSrv srv = { .listen_fd = listen_loopback(&port) };
    pthread_t th;
    assert(pthread_create(&th, NULL, http_srv_thread, &srv) == 0);

    char url[128];
    uint8_t body[256], hdr[128];

    // 1. Streaming GET + custom header lookup (case-insensitive).
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/hello", port);
    uint64_t h = bm_http_start((const uint8_t *)"GET", 3, (const uint8_t *)url, strlen(url), NULL, 0, NULL, 0, 5000, 0);
    assert(h != 0);
    size_t n = read_all_http(h, body, sizeof(body));
    assert(bm_http_state(h) == 1 && bm_http_status(h) == 200);
    assert(n == 11 && memcmp(body, "hello world", 11) == 0);
    size_t hn = bm_http_header(h, (const uint8_t *)"x-bloodify-test", 15, hdr, sizeof(hdr));
    assert(hn == 5 && memcmp(hdr, "hello", 5) == 0);
    bm_http_drop(h);
    assert(bm_http_under_way() == 0);

    // 2. Redirects are NOT followed.
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/redir", port);
    h = bm_http_start((const uint8_t *)"GET", 3, (const uint8_t *)url, strlen(url), NULL, 0, NULL, 0, 5000, 0);
    assert(h != 0);
    read_all_http(h, body, sizeof(body));
    assert(bm_http_state(h) == 1 && bm_http_status(h) == 302);
    bm_http_drop(h);

    // 3. POST with body & custom request header.
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/echo", port);
    const char *req_hdrs = "Content-Type: text/plain\n";
    const char *payload = "bloodify-post";
    h = bm_http_start((const uint8_t *)"POST", 4, (const uint8_t *)url, strlen(url),
                      (const uint8_t *)req_hdrs, strlen(req_hdrs),
                      (const uint8_t *)payload, strlen(payload), 5000, 0);
    assert(h != 0);
    n = read_all_http(h, body, sizeof(body));
    assert(bm_http_state(h) == 1 && bm_http_status(h) == 201);
    assert(n == strlen(payload) && memcmp(body, payload, n) == 0);
    bm_http_drop(h);

    // 4. Uppercase HTTP_PROXY routes non-local host through loopback proxy listener.
    char proxy_url[64];
    snprintf(proxy_url, sizeof(proxy_url), "http://127.0.0.1:%u", port);
    setenv("HTTP_PROXY", proxy_url, 1);
    const char *ext_url = "http://example.invalid/proxy-test";
    h = bm_http_start((const uint8_t *)"GET", 3, (const uint8_t *)ext_url, strlen(ext_url), NULL, 0, NULL, 0, 5000, 0);
    assert(h != 0);
    n = read_all_http(h, body, sizeof(body));
    assert(bm_http_state(h) == 1 && bm_http_status(h) == 200);
    assert(srv.saw_proxy_req && n == 5 && memcmp(body, "PROXY", 5) == 0);
    bm_http_drop(h);

    // 5. NO_PROXY bypasses HTTP_PROXY cleanly.
    setenv("HTTP_PROXY", "http://127.0.0.1:1", 1);
    setenv("NO_PROXY", "127.0.0.1", 1);
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/hello", port);
    h = bm_http_start((const uint8_t *)"GET", 3, (const uint8_t *)url, strlen(url), NULL, 0, NULL, 0, 5000, 0);
    assert(h != 0);
    n = read_all_http(h, body, sizeof(body));
    assert(bm_http_state(h) == 1 && bm_http_status(h) == 200 && n == 11);
    bm_http_drop(h);

    unsetenv("HTTP_PROXY");
    unsetenv("NO_PROXY");
    atomic_store(&srv.stop, true);
    pthread_join(th, NULL);
    close(srv.listen_fd);
    assert(bm_http_under_way() == 0);
    printf("http+proxy: OK\n");
}

static void test_ws(void) {
    assert(bm_ws_start((const uint8_t *)"http://127.0.0.1:9/x", 20) == 0);
    assert(bm_ws_start((const uint8_t *)"ws:///missing-host", 18) == 0);

    uint16_t port = 0;
    WsSrv srv = { .listen_fd = listen_loopback(&port) };
    pthread_t th;
    assert(pthread_create(&th, NULL, ws_srv_thread, &srv) == 0);

    char url[128];
    snprintf(url, sizeof(url), "ws://127.0.0.1:%u/dealer?token=abc", port);
    uint64_t h = bm_ws_start((const uint8_t *)url, strlen(url));
    assert(h != 0);

    // Send before handshake finishes (tests queued TX).
    const char *msg = "hello-ws";
    bm_ws_send(h, (const uint8_t *)msg, strlen(msg));

    // Receive echoed text message.
    int64_t sz = -1;
    for (int i = 0; i < 200 && (sz = bm_ws_size(h)) == -1; i++) usleep(10000);
    assert(sz == (int64_t)strlen(msg));
    uint8_t buf[128];
    assert(bm_ws_take(h, buf, sizeof(buf)) == strlen(msg) && memcmp(buf, msg, strlen(msg)) == 0);

    // Receive fragmented message reassembled as one.
    sz = -1;
    for (int i = 0; i < 200 && (sz = bm_ws_size(h)) == -1; i++) usleep(10000);
    assert(sz == 11);
    assert(bm_ws_take(h, buf, sizeof(buf)) == 11 && memcmp(buf, "frag-joined", 11) == 0);

    // Send client ping -> server replies with pong and closes.
    int64_t ms = bm_ws_ping(h, 1);
    assert(ms >= 0);

    sz = -1;
    for (int i = 0; i < 200 && (sz = bm_ws_size(h)) != -2; i++) usleep(10000);
    assert(sz == -2);

    bm_ws_drop(h);
    close(srv.listen_fd);
    pthread_join(th, NULL);
    assert(srv.got_pong);
    printf("ws: OK\n");
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    test_os_version();
    test_vault();
    test_disk();
    test_http_and_proxy();
    test_ws();
    printf("ALL LINUX C SMOKE TESTS PASSED\n");
    return 0;
}

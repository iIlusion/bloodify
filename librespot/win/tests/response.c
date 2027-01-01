// Build separately from win.c. Exercise the WinHTTP response buffer without a server.
#include "../win.c"

static const wchar_t reply[] =
    L"HTTP/1.1 206 Partial Content\r\n"
    L"X: \r\n"
    L"X-TEST:  a\u00e7\u00e3o\r\n"
    L"X-TEST-TWO: no\r\n"
    L"X-A-Long-Header-Name-That-Does-Not-Fit-In-The-Short-Buffer: yes\r\n"
    L"Content-Range: bytes 0-65535/999999\r\n\r\n";

static bool value(uint64_t h, const char *name, const char *expected) {
    uint8_t bytes[64];
    size_t n = bm_http_header(h, (const uint8_t *)name, strlen(name), bytes, sizeof bytes);
    return n == strlen(expected) && !memcmp(bytes, expected, n);
}

static DWORD WINAPI read_headers(void *ptr) {
    uint64_t h = (uintptr_t)ptr;
    for (int k = 0; k < 512; k++) {
        if (!value(h, "x-test", "a\xc3\xa7\xc3\xa3o") ||
            !value(h, "Content-Range", "bytes 0-65535/999999")) return 1;
    }
    return 0;
}

static DWORD WINAPI wait_for_choice(void *ptr) {
    return bm_http_pending((uintptr_t)ptr, 171, 5000);
}

static int check_choice(void) {
    Request q = {0};
    q.status = 206;
    q.len = 170;
    HANDLE listener = CreateThread(NULL, 0, wait_for_choice, &q, 0, NULL);
    if (!listener) return 25;
    ULONGLONG until = GetTickCount64() + 3000;
    for (;;) {
        AcquireSRWLockExclusive(&q.lock);
        bool waiting = q.watching != 0;
        ReleaseSRWLockExclusive(&q.lock);
        if (waiting || GetTickCount64() >= until) break;
        Sleep(1);
    }
    // An input wake lets the caller recheck the queue. It must not make
    // the response look ready or discard its already published bytes.
    bm_http_priority();
    DWORD result = 0;
    bool woke = WaitForSingleObject(listener, 2000) == WAIT_OBJECT_0;
    bool ok = woke && GetExitCodeThread(listener, &result) && result == 1;
    if (!woke) WaitForSingleObject(listener, INFINITE);
    CloseHandle(listener);
    if (!ok || q.watching || q.taken || q.len != 170 || q.done) return 26;
    // A selection made between the inbox check and the wait is not lost.
    ULONGLONG start = GetTickCount64();
    bm_http_priority();
    if (!bm_http_pending((uintptr_t)&q, 171, 5000) || GetTickCount64() - start >= 3000) return 27;
    return 0;
}

int main(void) {
    int check = check_choice();
    if (check) return check;
    Request q = {0};
    uint64_t h = (uintptr_t)&q;
    if (bm_http_ready(h) || !value(h, "unknown", "")) return 1;
    // Header-only and fragmented replies can still wait. Rejections and EOF cannot.
    if (!bm_http_pending(h, 171, 0) || !bm_http_pending(h, 0, 0)) return 14;
    q.status = 206;
    q.len = 179;
    q.taken = 9;
    if (!bm_http_pending(h, 171, 0)) return 15;
    ++q.len;
    if (bm_http_pending(h, 171, 0) || !bm_http_pending(h, 0, 0)) return 16;
    q.len = q.taken = 0;
    q.status = 404;
    if (bm_http_pending(h, 171, 0)) return 17;
    q.status = 206;
    q.done = true;
    if (bm_http_pending(h, 171, 0) || bm_http_pending(h, 0, 0)) return 18;
    q.done = false;
    q.raw = _wcsdup(reply);
    if (!q.raw || !value(h, "X", "") || !value(h, "", "") ||
        !value(h, "X-TES", "") || !value(h, "X-Test-Two", "no") ||
        !value(h, "x-a-long-Header-name-that-does-not-fit-in-the-short-buffer", "yes")) return 2;
    uint8_t bytes[8];
    if (bm_http_header(h, (const uint8_t *)"x-test", 6, bytes, 6) ||
        bm_http_header(h, (const uint8_t *)"x-test", 6, bytes, 7) != 6 ||
        bm_http_header(h, (const uint8_t *)"x-test", 6, bytes, 0)) return 3;
    HANDLE threads[3];
    for (size_t i = 0; i < 3; i++) {
        threads[i] = CreateThread(NULL, 0, read_headers, &q, 0, NULL);
        if (!threads[i]) return 4;
    }
    if (WaitForMultipleObjects(3, threads, TRUE, 10000) != WAIT_OBJECT_0) return 5;
    for (size_t i = 0; i < 3; i++) {
        DWORD code = 0;
        if (!GetExitCodeThread(threads[i], &code) || code) return 6;
        CloseHandle(threads[i]);
    }
    if (memcmp(q.raw, reply, sizeof reply)) return 7;
    free(q.raw);

    // Preserve every unread byte when a partial read is followed by an append.
    const size_t size = 327681;
    uint8_t *out = malloc(size);
    if (!out || !reserve_reply(&q, 8192)) return 8;
    for (; q.len < 8192; q.len++) q.data[q.len] = (uint8_t)q.len;
    if (bm_http_take(h, out, 7000) != 7000 || bm_http_ready(h) != 1192) return 9;
    if (!reserve_reply(&q, 3000) || q.taken || q.len != 1192 || q.room < 4192) return 10;
    if (!reserve_reply(&q, size - 8192)) return 11;
    for (; q.len < size - 7000; q.len++) q.data[q.len] = (uint8_t)(q.len + 7000);
    q.done = true;
    if (bm_http_ready(h) != size - 7000 || bm_http_state(h) != 1 ||
        bm_http_take(h, out + 7000, size - 7000) != size - 7000 || bm_http_ready(h)) return 12;
    for (size_t i = 0; i < size; i++) if (out[i] != (uint8_t)i) return 13;
    // A read may drain the entire published prefix while WinHTTP owns
    // the following bytes. Keep that reservation stable until publication.
    q.done = false;
    if (!reserve_reply(&q, 9) || q.len || q.taken) return 19;
    memcpy(q.data, "one", 3);
    q.len = 3;
    if (!reserve_reply(&q, 6)) return 20;
    uint8_t *tail = q.data + q.len;
    if (bm_http_take(h, out, 9) != 3 || memcmp(out, "one", 3)) return 21;
    memcpy(tail, "second", 6);
    if (bm_http_ready(h) || bm_http_take(h, out, 9) ||
        !bm_http_pending(h, 1, 0) || tail != q.data + q.len) return 22;
    q.len += 6;
    if (bm_http_pending(h, 6, 0) || bm_http_take(h, out, 9) != 6 ||
        memcmp(out, "second", 6) || bm_http_ready(h)) return 23;
    if (!reserve_reply(&q, 1) || q.taken || q.len) return 24;
    free(out);
    free(q.data);
    puts("response: immutable headers and complete reads across compaction");
    return 0;
}

// Exercise the Windows cache writer with a barrier around new-file creation.
// Build as a standalone test like queued.c and run in a writable directory.
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>

static HANDLE create_seen, allow;
static _Atomic int calls;
static _Atomic int delays, must_fail;

static HANDLE WINAPI gate(LPCWSTR path, DWORD access, DWORD sharing,
        LPSECURITY_ATTRIBUTES security, DWORD disposition, DWORD attrs, HANDLE model) {
    if (disposition == CREATE_NEW) {
        calls++;
        if (delays) {
            SetEvent(create_seen);
            if (WaitForSingleObject(allow, 12000) != WAIT_OBJECT_0) { SetLastError(ERROR_TIMEOUT); return INVALID_HANDLE_VALUE; }
        }
        if (must_fail) { SetLastError(ERROR_ACCESS_DENIED); return INVALID_HANDLE_VALUE; }
    }
    return CreateFileW(path, access, sharing, security, disposition, attrs, model);
}
#define CreateFileW gate
#include "../win.c"
#undef CreateFileW

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); return 1; } } while (0)

static void end(Job *j) { (void)j; }
static bool drain(void) {
    HANDLE done = CreateEventW(NULL, TRUE, FALSE, NULL);
    Job *j = calloc(1, sizeof *j);
    if (!done || !j) {
        if (done) CloseHandle(done);
        free(j);
        return false;
    }
    j->run = end;
    j->done = done;
    if (!later(j)) {
        CloseHandle(done);
        free(j);
        return false;
    }
    bool ok = WaitForSingleObject(done, 8000) == WAIT_OBJECT_0;
    CloseHandle(done);
    return ok;
}

int main(void) {
    char test_dir[80];
    int count = snprintf(test_dir, sizeof test_dir, "Bloodify-creation-test-%lu-%llu",
        GetCurrentProcessId(), (unsigned long long)GetTickCount64());
    CHECK(count > 0 && count < (int)sizeof test_dir && CreateDirectoryA(test_dir, NULL));
    const uint8_t *folder = (const uint8_t *)test_dir;
    const size_t n = (size_t)count;
    const uint8_t name[] = "4444444444444444444444444444444444444444.song";
    wchar_t *dir = wide(folder, n);
    CHECK(dir);
    wchar_t *path = in_folder(dir, L"4444444444444444444444444444444444444444.song");
    CHECK(path && GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES);
    create_seen = CreateEventW(NULL, TRUE, FALSE, NULL);
    allow = CreateEventW(NULL, TRUE, FALSE, NULL);
    CHECK(create_seen && allow);
    uint8_t bytes[] = {4, 8, 9, 7, 5}, out[5] = {0}, mark[] = {2, 3};
    const int limit = 8388608;
    CHECK(!bm_disk_open(folder, n, name, 44, limit, 0));
    delays = 1;
    uint64_t h = bm_disk_open(folder, n, name, 45, limit, 0);
    CHECK(h && WaitForSingleObject(create_seen, 6000) == WAIT_OBJECT_0 && calls == 1);
    CHECK(!bm_disk_length(h) && !bm_disk_get(h, 0, out, 5));
    CHECK(bm_disk_put(h, 1024, bytes, 5, 12, mark, 2) && bm_disk_state(h) == 1);
    CHECK(bm_disk_prepare(h, 1024, 5) && bm_disk_get(h, 1024, out, 5) && !memcmp(out, bytes, 5));
    bytes[1] = 11;
    CHECK(bm_disk_put(h, 1024, bytes, 5, 12, mark, 2) && bm_disk_get(h, 1024, out, 5) && !memcmp(out, bytes, 5));
    CHECK(GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES);
    SetEvent(allow);
    CHECK(drain() && bm_disk_state(h) == 0 && bm_disk_length(h) == 1029);
    CHECK(bm_disk_get(h, 12, out, 2) && !memcmp(out, mark, 2));
    bm_disk_close(h);
    h = bm_disk_open(folder, n, name, 45, limit, 0);
    CHECK(h && bm_disk_length(h) == 1029 && calls == 1 && bm_disk_get(h, 1024, out, 5) && !memcmp(out, bytes, 5));
    bm_disk_close(h);
    h = bm_disk_open(folder, n, name, 45, limit, 1);
    CHECK(h && !bm_disk_length(h));
    bm_disk_close(h);
    CHECK(DeleteFileW(path));

    // A second owner creates this path while the writer waits. Preserve it.
    ResetEvent(create_seen);
    ResetEvent(allow);
    h = bm_disk_open(folder, n, name, 45, limit, 0);
    CHECK(h && WaitForSingleObject(create_seen, 6000) == WAIT_OBJECT_0);
    HANDLE other = CreateFileW(path, GENERIC_WRITE, ALL_MAY, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(other != INVALID_HANDLE_VALUE && put_all(other, 0, mark, 2));
    CloseHandle(other);
    CHECK(bm_disk_put(h, 0, bytes, 5, 0, NULL, 0));
    SetEvent(allow);
    CHECK(drain() && bm_disk_state(h) == 2);
    bm_disk_close(h);
    h = bm_disk_open(folder, n, name, 45, limit, 0);
    CHECK(h && bm_disk_length(h) == 2 && bm_disk_get(h, 0, out, 2) && !memcmp(out, mark, 2));
    bm_disk_close(h);
    CHECK(DeleteFileW(path));

    // Closing early leaves the writer its reference, even on a failed create.
    delays = 0;
    must_fail = 1;
    h = bm_disk_open(folder, n, name, 45, limit, 0);
    CHECK(h && drain() && bm_disk_state(h) == 2 && !bm_disk_put(h, 0, bytes, 5, 0, NULL, 0));
    bm_disk_close(h);
    must_fail = 0;
    delays = 1;
    ResetEvent(allow);
    ResetEvent(create_seen);
    h = bm_disk_open(folder, n, name, 45, limit, 0);
    CHECK(h && WaitForSingleObject(create_seen, 6000) == WAIT_OBJECT_0);
    CHECK(bm_disk_put(h, 0, bytes, 5, 0, NULL, 0));
    bm_disk_close(h);
    SetEvent(allow);
    CHECK(drain());
    h = bm_disk_open(folder, n, name, 45, limit, 0);
    CHECK(h && bm_disk_length(h) == 5 && bm_disk_get(h, 0, out, 5) && !memcmp(out, bytes, 5));
    bm_disk_close(h);
    bm_disk_clear(folder, n);
    CHECK(GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES);
    CloseHandle(create_seen);
    CloseHandle(allow);
    free(path);
    free(dir);
    CHECK(RemoveDirectoryA(test_dir));
    puts("cache: creation, queued reads and writes, reopen, reset, race, failed create and early close OK");
    return 0;
}

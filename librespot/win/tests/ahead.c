// Build as a separate test. Block the cache reader without touching a real file.
#include <windows.h>
#include <stdint.h>
#include <stdatomic.h>

static HANDLE entered, proceed;
static _Atomic int reads;
static _Atomic uint32_t version;

static BOOL WINAPI delayed(HANDLE h, LPVOID data, DWORD n, LPDWORD used, LPOVERLAPPED at) {
    (void)h;
    reads++;
    uint32_t value = at->Offset + version;
    SetEvent(entered);
    if (WaitForSingleObject(proceed, 8000) != WAIT_OBJECT_0 || n != sizeof value) return FALSE;
    memcpy(data, &value, n);
    *used = n;
    return TRUE;
}
// Release the simulated read only when the caller is actually waiting for it.
// Widen the test timeout so that scheduler jitter cannot decide the result.
static int waits;
static PCONDITION_VARIABLE target;
static BOOL WINAPI waiting(PCONDITION_VARIABLE condition, PSRWLOCK lock, DWORD ms, ULONG flags) {
    if (ms == 4 && condition == target) {
        waits++;
        SetEvent(proceed);
        ms = 5000;
    }
    return SleepConditionVariableSRW(condition, lock, ms, flags);
}
#define SleepConditionVariableSRW waiting
#define ReadFile delayed
#include "../win.c"
#undef ReadFile
#undef SleepConditionVariableSRW

static bool ready(uint64_t h, uint64_t at) {
    for (unsigned i = 0; i < 5000; i++) {
        if (bm_disk_prepare(h, at, 4)) return true;
        Sleep(1);
    }
    return false;
}

static bool released(File *f) {
    for (unsigned i = 0; i < 5000; i++) {
        if (f->owners == 1) return true;
        Sleep(1);
    }
    return false;
}

static bool received(uint64_t h, uint64_t at, uint32_t want) {
    uint32_t value = 0;
    return bm_disk_get(h, at, (uint8_t *)&value, sizeof value) && value == want;
}

static void replace_piece(Job *j) {
    version++;
    j->file->waiting -= (int64_t)j->n;
}

int main(void) {
    File *f = calloc(1, sizeof *f);
    entered = CreateEventW(NULL, TRUE, FALSE, NULL);
    proceed = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE done = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!entered || !proceed || !done || !f) return 1;
    f->h = INVALID_HANDLE_VALUE;
    f->owners = 1;
    uint64_t h = (uintptr_t)f;
    if (!bm_disk_prepare(h, 0, 0) || !bm_disk_prepare(h, 0, 65537) || reads) return 2;

    // Repeated polls and a different speculative position cannot queue more reads.
    if (bm_disk_prepare(h, 4096, 4) || WaitForSingleObject(entered, 5000) != WAIT_OBJECT_0) return 3;
    if (bm_disk_prepare(h, 4096, 4) || bm_disk_prepare(h, 8192, 4) || reads != 1) return 4;
    SetEvent(proceed);
    if (!ready(h, 4096) || !received(h, 4096, 4096) || reads != 1 || !released(f)) return 5;
    if (!ready(h, 8192) || !received(h, 8192, 8192) || reads != 2 || !released(f)) return 6;

    // A replacement racing a read invalidates the old copy before it can be used.
    ResetEvent(entered);
    ResetEvent(proceed);
    if (bm_disk_prepare(h, 8192, 4) || WaitForSingleObject(entered, 5000) != WAIT_OBJECT_0) return 7;
    Job *j = calloc(1, sizeof *j + 4);
    if (!j) return 8;
    j->at = 8192;
    j->n = 4;
    j->file = f;
    j->run = replace_piece;
    j->done = done;
    f->owners++;
    f->waiting += 4;
    if (!later(j) || WaitForSingleObject(done, 5000) != WAIT_OBJECT_0) return 9;
    SetEvent(proceed);
    if (!released(f) || !received(h, 8192, 8193) || reads != 4) return 10;

    // A required read of a piece already in flight should use the worker's result.
    ResetEvent(entered);
    ResetEvent(proceed);
    target = &f->staged_done;
    if (bm_disk_prepare(h, 16384, 4) || WaitForSingleObject(entered, 5000) != WAIT_OBJECT_0) return 14;
    if (!received(h, 16384, 16385) || waits != 1 || !released(f) || reads != 5) return 15;

    // Closing the song while a read runs leaves the worker its own reference.
    ResetEvent(entered);
    ResetEvent(proceed);
    if (bm_disk_prepare(h, 12288, 4) || WaitForSingleObject(entered, 5000) != WAIT_OBJECT_0) return 11;
    f->owners++; // The test keeps the last reference for the check.
    bm_disk_close(h);
    if (f->owners != 2) return 12;
    SetEvent(proceed);
    if (!released(f) || reads != 6) return 13;
    bm_disk_close(h);
    CloseHandle(entered);
    CloseHandle(proceed);
    CloseHandle(done);
    puts("cache: staged, consumed, replaced and closed safely");
    return 0;
}

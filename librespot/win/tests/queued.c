// Build this file by itself with the same flags and libraries as win.c.
// Hold the writer at an event. All reads happen before any write can complete.
#include "../win.c"

static HANDLE entered, proceed;

static void waiting_write(Job *j) {
    SetEvent(entered);
    WaitForSingleObject(proceed, INFINITE);
    j->file->waiting -= (int64_t)j->n;
}

static void barrier(Job *j) { (void)j; }

static bool received(File *f, uint64_t at, uint32_t expected) {
    uint32_t read = 0;
    return bm_disk_get((uintptr_t)f, at, (uint8_t *)&read, sizeof read) && read == expected;
}

int main(void) {
    // Deliberately invalid handles make any accidental read from disk fail.
    File f = {.h = INVALID_HANDLE_VALUE, .owners = 2, .waiting = 4};
    File other = {.h = INVALID_HANDLE_VALUE, .owners = 1, .waiting = 4};
    entered = CreateEventW(NULL, TRUE, FALSE, NULL);
    proceed = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE done = CreateEventW(NULL, TRUE, FALSE, NULL);
    Job *first = calloc(1, sizeof *first + 4);
    Job *end = calloc(1, sizeof *end);
    if (!entered || !proceed || !done || !first || !end) return 2;
    first->file = &f;
    first->at = 8192;
    first->n = 4;
    first->run = waiting_write;
    uint32_t one = 1, two = 2, three = 3;
    memcpy(first->data, &one, 4);
    if (!later(first) || WaitForSingleObject(entered, 5000) != WAIT_OBJECT_0) return 3;
    int misses = !received(&f, 8192, one);
    if (!bm_disk_put((uintptr_t)&f, 8196, (const uint8_t *)&two, 4, 0, NULL, 0)) return 4;
    misses += !received(&f, 8196, two);
    if (!bm_disk_put((uintptr_t)&f, 8192, (const uint8_t *)&three, 4, 0, NULL, 0)) return 5;
    misses += !received(&f, 8192, three);
    uint8_t b[5];
    if (bm_disk_get((uintptr_t)&other, 8192, b, 4) ||
        bm_disk_get((uintptr_t)&f, 8192, b, 5) ||
        bm_disk_get((uintptr_t)&f, 8195, b, 4)) return 6;
    // Simulate a full disk for the two real jobs. Neither should attempt I/O.
    f.refused = true;
    end->run = barrier;
    end->done = done;
    if (!later(end)) return 7;
    SetEvent(proceed);
    if (WaitForSingleObject(done, 5000) != WAIT_OBJECT_0) return 8;
    CloseHandle(done);
    CloseHandle(proceed);
    CloseHandle(entered);
    if (f.waiting != 0 || f.owners != 1 || bm_disk_get((uintptr_t)&f, 8192, b, 4)) return 9;
    printf("queued and in-flight reads missed: %d/3\n", misses);
    return misses != 0;
}

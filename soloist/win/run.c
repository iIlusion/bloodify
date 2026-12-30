// Runs a program without a window. Its lines come through a pipe as they are written, no secret need stand among its
// arguments, and it ends with us however we end: it lives in a job of ours, which Windows closes with the last handle.
// The same calls as `mac/run.c`; `fd` is a place in the table below. One thread calls them.
#include <windows.h>
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MOST 16
static struct { HANDLE process, in, out; DWORD pid; } g_child[MOST];

static wchar_t *wide(const char *p, int n) { // `n` -1: up to the 0
    int k = MultiByteToWideChar(CP_UTF8, 0, p, n, NULL, 0);
    wchar_t *w = calloc((size_t)k + 1, sizeof *w);
    if (w) MultiByteToWideChar(CP_UTF8, 0, p, n, w, k);
    for (wchar_t *c = w; c && *c; c++) if (*c == L'/' && n != -1) *c = L'\\';
    return w;
}
static void shut(HANDLE *h) { if (*h) CloseHandle(*h); *h = NULL; }

static _Atomic(HANDLE) g_job;
static HANDLE job(void) {
    if (!g_job && (g_job = CreateJobObjectW(NULL, NULL))) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION l = {.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE};
        SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &l, sizeof l);
    }
    return g_job;
}
// Windows gets back the memory of all that run and what they started; what they use returns at once. Any thread may call it.
void so_rest(void) {
    struct { JOBOBJECT_BASIC_PROCESS_ID_LIST l; ULONG_PTR more[MOST]; } all;
    if (!g_job || !QueryInformationJobObject(g_job, JobObjectBasicProcessIdList, &all, sizeof all, NULL)) return;
    for (DWORD i = 0; i < all.l.NumberOfProcessIdsInList; i++) {
        HANDLE h = OpenProcess(PROCESS_SET_QUOTA, FALSE, (DWORD)all.l.ProcessIdList[i]);
        if (h) { SetProcessWorkingSetSize(h, (SIZE_T)-1, (SIZE_T)-1); CloseHandle(h); }
    }
}

// One argument as every C program reads it back: in quotes, with the backslashes before a quote doubled.
static wchar_t *quote(wchar_t *to, const wchar_t *s) {
    *to++ = L'"';
    for (size_t slashes = 0;; s++) {
        if (*s == L'\\') { slashes++; continue; }
        for (size_t i = 0; i < (*s == 0 || *s == L'"' ? 2 * slashes : slashes); i++) *to++ = L'\\';
        slashes = 0;
        if (!*s) break;
        if (*s == L'"') *to++ = L'\\';
        *to++ = *s;
    }
    *to++ = L'"';
    return to;
}

// `words`: the program and its arguments, each ended by a 0. Answers the process, and its place in `fd`; -1 on failure.
int32_t so_start(const uint8_t *words, size_t n, int32_t *fd) {
    int at = 0;
    while (at < MOST && g_child[at].process) at++;
    if (at == MOST || !n || words[n - 1] || !job()) return -1;
    wchar_t *program = wide((const char *)words, (int)strlen((const char *)words)), full[MAX_PATH];
    if (program && !wcsncmp(program, L"%SystemRoot%", 12) && ExpandEnvironmentStringsW(program, full, MAX_PATH) <= MAX_PATH) { free(program); program = _wcsdup(full); }
    wchar_t *line = calloc(2 * n + 256, sizeof *line), *end = line;
    for (size_t i = 0; line && i < n; i += strlen((const char *)words + i) + 1) {
        wchar_t *w = wide((const char *)words + i, -1);
        if (w && (size_t)(end - line) + 2 * wcslen(w) + 4 < 2 * n + 256) { if (i) *end++ = L' '; end = quote(end, w); }
        free(w);
    }
    SECURITY_ATTRIBUTES theirs = {.nLength = sizeof theirs, .bInheritHandle = TRUE};
    HANDLE in[2] = {0}, out[2] = {0}, jobs[1] = {job()};
    size_t size = 0;
    InitializeProcThreadAttributeList(NULL, 2, 0, &size);
    LPPROC_THREAD_ATTRIBUTE_LIST how = malloc(size);
    PROCESS_INFORMATION p = {0};
    BOOL ok = program && line && how && InitializeProcThreadAttributeList(how, 2, 0, &size);
    bool listed = ok;
    ok = ok && CreatePipe(&in[0], &in[1], &theirs, 0) && CreatePipe(&out[0], &out[1], &theirs, 1 << 16) &&
         SetHandleInformation(in[1], HANDLE_FLAG_INHERIT, 0) && SetHandleInformation(out[0], HANDLE_FLAG_INHERIT, 0);
    if (ok) {
        // It gets these two of our handles and no other, and is in the job before it does anything.
        HANDLE give[2] = {in[0], out[1]};
        STARTUPINFOEXW s = {.StartupInfo = {.cb = sizeof s, .dwFlags = STARTF_USESTDHANDLES, .hStdInput = in[0], .hStdOutput = out[1], .hStdError = out[1]}, .lpAttributeList = how};
        ok = UpdateProcThreadAttribute(how, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, give, sizeof give, NULL, NULL) && UpdateProcThreadAttribute(how, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, jobs, sizeof jobs, NULL, NULL);
        // Whether Ctrl-C is ignored is handed down, and `so_kill` asks with it.
        SetConsoleCtrlHandler(NULL, FALSE);
        ok = ok && CreateProcessW(program, line, NULL, NULL, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, NULL, NULL, &s.StartupInfo, &p);
    }
    if (listed) DeleteProcThreadAttributeList(how);
    free(how); free(program); free(line);
    shut(&in[0]); shut(&out[1]);
    if (!ok) { shut(&in[1]); shut(&out[0]); return -1; }
    CloseHandle(p.hThread);
    g_child[at].process = p.hProcess; g_child[at].in = in[1]; g_child[at].out = out[0]; g_child[at].pid = p.dwProcessId;
    *fd = at;
    return (int32_t)p.dwProcessId;
}

// How many bytes came: 0 for none now.
size_t so_read(int32_t fd, uint8_t *out, size_t cap) {
    DWORD n = 0;
    if (fd < 0 || fd >= MOST || !g_child[fd].out || !PeekNamedPipe(g_child[fd].out, NULL, 0, NULL, &n, NULL) || !n) return 0;
    return ReadFile(g_child[fd].out, out, n < cap ? n : (DWORD)cap, &n, NULL) ? n : 0;
}
int32_t so_write(int32_t fd, const uint8_t *p, size_t n) {
    DWORD k = 0;
    return fd >= 0 && fd < MOST && g_child[fd].in && WriteFile(g_child[fd].in, p, (DWORD)n, &k, NULL) && k == n;
}
void so_close(int32_t fd) {
    if (fd < 0 || fd >= MOST) return;
    shut(&g_child[fd].in); shut(&g_child[fd].out); shut(&g_child[fd].process);
    g_child[fd].pid = 0;
}

static HANDLE process_of(int32_t pid) {
    for (int i = 0; i < MOST; i++) if (g_child[i].process && g_child[i].pid == (DWORD)pid) return g_child[i].process;
    return NULL;
}
// -1 while it runs, else its exit code; those of a crash are large.
int32_t so_ended(int32_t pid) {
    HANDLE h = process_of(pid);
    DWORD code = 255;
    if (h && WaitForSingleObject(h, 0) == WAIT_TIMEOUT) return -1;
    if (h) GetExitCodeProcess(h, &code);
    return (int32_t)(code & 0x7FFFFFFF);
}

// We stand at its console only to say this, and it is not meant for us. Any thread may still be told a moment later.
static BOOL WINAPI not_us(DWORD what) { return what == CTRL_C_EVENT || what == CTRL_BREAK_EVENT; }
// 9 ends it at once; anything else asks it to end, as Ctrl-C would.
void so_kill(int32_t pid, int32_t sig) {
    if (pid <= 4) return;
    if (sig != 9) {
        bool had = FreeConsole();
        if (AttachConsole((DWORD)pid)) {
            // Only now: with a new console Windows forgets who listened at the old one.
            if (SetConsoleCtrlHandler(not_us, TRUE)) GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0);
            Sleep(50); // it goes to all who stand there at that moment, us too
            FreeConsole();
        }
        if (had) AttachConsole(ATTACH_PARENT_PROCESS);
        return;
    }
    HANDLE h = process_of(pid), other = h ? NULL : OpenProcess(PROCESS_TERMINATE, FALSE, (DWORD)pid);
    if (h || other) TerminateProcess(h ? h : other, 1);
    if (other) CloseHandle(other);
}

static bool identity(HANDLE f, BY_HANDLE_FILE_INFORMATION *i) {
    bool ok = f != INVALID_HANDLE_VALUE && GetFileInformationByHandle(f, i);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    return ok;
}
static HANDLE see(const wchar_t *path) { return CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL); }
// Whether that process runs the program at `path`, however either is written.
int32_t so_runs(int32_t pid, const uint8_t *path, size_t n) {
    wchar_t at[1024], *want = wide((const char *)path, (int)n);
    DWORD k = 1024;
    BY_HANDLE_FILE_INFORMATION a, b;
    HANDLE h = pid > 4 ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, (DWORD)pid) : NULL;
    bool same = h && want && WaitForSingleObject(h, 0) == WAIT_TIMEOUT && QueryFullProcessImageNameW(h, 0, at, &k) && identity(see(at), &a) && identity(see(want), &b) &&
                a.dwVolumeSerialNumber == b.dwVolumeSerialNumber && a.nFileIndexHigh == b.nFileIndexHigh && a.nFileIndexLow == b.nFileIndexLow;
    if (h) CloseHandle(h);
    free(want);
    return same;
}

// Whether the program bears a signature that Windows trusts, and it is that of `who`, the firm's name in the certificate.
int32_t so_signed(const uint8_t *path, size_t n, const uint8_t *who, size_t wn) {
    wchar_t *at = wide((const char *)path, (int)n), *want = wide((const char *)who, (int)wn), name[256] = L"";
    WINTRUST_FILE_INFO file = {.cbStruct = sizeof file, .pcwszFilePath = at};
    WINTRUST_DATA d = {.cbStruct = sizeof d, .dwUIChoice = WTD_UI_NONE, .fdwRevocationChecks = WTD_REVOKE_NONE, .dwUnionChoice = WTD_CHOICE_FILE, .pFile = &file, .dwStateAction = WTD_STATEACTION_VERIFY, .dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL};
    GUID how = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    bool good = at && want && WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &how, &d) == 0;
    CRYPT_PROVIDER_DATA *p = good ? WTHelperProvDataFromStateData(d.hWVTStateData) : NULL;
    CRYPT_PROVIDER_SGNR *s = p ? WTHelperGetProvSignerFromChain(p, 0, FALSE, 0) : NULL;
    CRYPT_PROVIDER_CERT *c = s ? WTHelperGetProvCertFromChain(s, 0) : NULL;
    good = c && CertGetNameStringW(c->pCert, CERT_NAME_ATTR_TYPE, 0, (void *)szOID_ORGANIZATION_NAME, name, 256) > 1 && !wcscmp(name, want);
    d.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &how, &d);
    free(at);
    free(want);
    return good;
}

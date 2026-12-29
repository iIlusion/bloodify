// Runs a program on a terminal of its own. That gives three things at once: its lines come as they are written, no secret
// need stand among its arguments, and it ends with us however we end: the terminal then hangs up on it.
#define _DEFAULT_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pty.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

// `words`: the program and its arguments, each ended by a 0. Answers the process, and its terminal in `fd`; -1 on failure.
int32_t so_start(const uint8_t *words, size_t n, int32_t *fd) {
    char *argv[64];
    int argc = 0;
    if (!n || words[n - 1]) return -1;
    for (size_t i = 0; i < n && argc < 63; i += strlen((const char *)words + i) + 1) argv[argc++] = (char *)words + i;
    argv[argc] = NULL;
    struct termios raw = {0};
    cfmakeraw(&raw);
    cfsetspeed(&raw, B9600);
    long most = sysconf(_SC_OPEN_MAX);
    if (most < 0) most = 1024;
    if (most > 4096) most = 4096;
    int master;
    pid_t pid = forkpty(&master, NULL, &raw, NULL);
    if (pid < 0) return -1;
    if (pid == 0) {
        for (int i = 3; i < (int)most; i++) close(i);
        signal(SIGHUP, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        umask(077);
        execv(argv[0], argv);
        _exit(127);
    }
    fcntl(master, F_SETFD, FD_CLOEXEC);
    fcntl(master, F_SETFL, O_NONBLOCK);
    *fd = master;
    return (int32_t)pid;
}

// How many bytes came: 0 for none now.
size_t so_read(int32_t fd, uint8_t *out, size_t cap) {
    ssize_t n = read(fd, out, cap);
    return n > 0 ? (size_t)n : 0;
}
int32_t so_write(int32_t fd, const uint8_t *p, size_t n) { return write(fd, p, n) == (ssize_t)n; }
void so_close(int32_t fd) { close(fd); }

// -1 while it runs, else its exit code, or 256 and the signal that ended it.
int32_t so_ended(int32_t pid) {
    int s;
    pid_t r = waitpid(pid, &s, WNOHANG);
    if (r == 0 || (r < 0 && errno == EINTR)) return -1;
    if (r < 0) return 255;
    return WIFEXITED(s) ? WEXITSTATUS(s) : 256 + WTERMSIG(s);
}
void so_kill(int32_t pid, int32_t sig) { if (pid > 1) kill(pid, sig); }

// Whether that process runs the program at `path`, which must be a real path.
int32_t so_runs(int32_t pid, const uint8_t *path, size_t n) {
    if (pid <= 1) return 0;
    char link[64];
    int lk = snprintf(link, sizeof link, "/proc/%d/exe", pid);
    if (lk < 0 || (size_t)lk >= sizeof link) return 0;
    char at[PATH_MAX];
    ssize_t k = readlink(link, at, sizeof at);
    return k > 0 && k < (ssize_t)sizeof at && (size_t)k == n && !memcmp(at, path, n);
}

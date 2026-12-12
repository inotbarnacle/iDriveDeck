/* Start a helper program from the plugin or a tool without blocking: stdin/stdout/stderr go to /dev/null
 * (or a log file), signals start at their defaults, and the environment is replaced by one that can find
 * the car's system libraries. Returns the child pid, or -1. */
#ifndef MTOOLS_SPAWN_H
#define MTOOLS_SPAWN_H

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef __cplusplus
extern "C" {
#endif

static inline pid_t mtools_spawn(const char* const* argv, const char* log_path) {
    /* /fs/sda0/lib too: the picture tool needs libz.so.2, listed there on the car (review 2026-11-27). */
    static char ld_path[] = "LD_LIBRARY_PATH=/lib:/usr/lib:/boot/lib:/opt/sys/lib:/fs/sda0/lib:/lib/graphics/omap5430";
    static char graphics_root[] = "GRAPHICS_ROOT=/lib/graphics/omap5430";
    char* environment[] = {ld_path, graphics_root, 0};
    int null_fd = open("/dev/null", O_RDWR);
    int out_fd = -1;
    int fds[3];
    struct inheritance inherit;
    pid_t child;
    if (null_fd < 0) return -1;
    if (log_path) out_fd = open(log_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    fds[0] = null_fd;
    fds[1] = out_fd >= 0 ? out_fd : null_fd;
    fds[2] = out_fd >= 0 ? out_fd : null_fd;
    memset(&inherit, 0, sizeof inherit);
    inherit.flags = SPAWN_SETSIGDEF | SPAWN_SETSIGMASK;
    sigfillset(&inherit.sigdefault);
    sigemptyset(&inherit.sigmask);
    child = spawn(argv[0], 3, fds, &inherit, (char* const*)argv, environment);
    close(null_fd);
    if (out_fd >= 0) close(out_fd);
    return child;
}

/* Non-blocking check on a child. Returns 1 and sets *exit_code (-1 if it did not exit normally) once the
 * child has ended, 0 while it is still running. A pid that is not our child counts as ended with -1. */
static inline int mtools_reap(pid_t child, int* exit_code) {
    int status = 0;
    pid_t r;
    if (child <= 0) { *exit_code = -1; return 1; }
    do { r = waitpid(child, &status, WNOHANG); } while (r < 0 && errno == EINTR);
    if (r == 0 || (r < 0 && errno == ECHILD &&
                   (kill(child, 0) == 0 || errno != ESRCH))) return 0;
    *exit_code = (r == child && WIFEXITED(status)) ? WEXITSTATUS(status) : -1;
    return 1;
}

#ifdef __cplusplus
}
#endif

#endif

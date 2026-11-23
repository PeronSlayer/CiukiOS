/* fx-picfreeze round 2: apps/desktop/fd_guard.c linked as the desktop links
 * it (-Wl,--wrap=close,--wrap=dup2). A close() of the protected output,
 * display or input number, direct or through a stored close pointer (the
 * desktop's d->ops.close), and a dup2() onto it are refused with EBADF and
 * leave the descriptor open; unprotected numbers close normally; the
 * desktop's own replacement (unguard, close) works; the record is rate
 * limited (8, then every 64th). test_fd_guard.py checks the records.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include "fd_guard.h"

#define CHECK(c) do { if (!(c)) { fprintf(stdout, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

struct desk_ops_model { int (*close)(int); };
static const struct desk_ops_model ops = { close };

static int open_null(void) { int fd = open("/dev/null", O_RDONLY | O_CLOEXEC); CHECK(fd >= 0); return fd; }
static int is_open(int fd) { return fcntl(fd, F_GETFD) >= 0; }

int main(void)
{
    CHECK(desk_fd_guard && desk_fd_unguard && desk_fd_guarded && desk_fd_guard_refusals);
    int display = open_null(), input = open_null(), output = open_null(), other = open_null();
    desk_fd_guard(display, DESK_FD_DISPLAY); desk_fd_guard(input, DESK_FD_INPUT); desk_fd_guard(output, DESK_FD_OUTPUT);
    CHECK(desk_fd_guarded(output) == DESK_FD_OUTPUT && !desk_fd_guarded(other) && !desk_fd_guarded(-1) && !desk_fd_guarded(100000));
    struct stat before, after; CHECK(!fstat(output, &before));
    /* 1. The stray close of the output, direct and through the ops pointer. */
    errno = 0; CHECK(close(output) == -1 && errno == EBADF && is_open(output));
    errno = 0; CHECK(ops.close(output) == -1 && errno == EBADF && is_open(output));
    /* 2. dup2 onto the protected number (would replace it), and onto itself. */
    errno = 0; CHECK(dup2(other, output) == -1 && errno == EBADF);
    CHECK(!fstat(output, &after) && after.st_ino == before.st_ino && after.st_dev == before.st_dev);
    CHECK(dup2(output, output) == output);
    /* 3. The display and input grants are protected the same way. */
    CHECK(close(display) == -1 && close(input) == -1 && is_open(display) && is_open(input));
    CHECK(desk_fd_guard_refusals() == 5);
    /* 4. Unprotected numbers close and dup2 normally. */
    int spare = open_null();
    CHECK(dup2(other, spare) == spare && !close(spare) && !is_open(spare));
    CHECK(!close(other) && !is_open(other));
    /* 5. The desktop's own replacement (display_poll, the recovery):
     * protection lifted from the old number, the new one protected. */
    int replacement = open_null();
    desk_fd_unguard(output); CHECK(!close(output) && !is_open(output));
    desk_fd_guard(replacement, DESK_FD_OUTPUT);
    CHECK(close(replacement) == -1 && is_open(replacement) && desk_fd_guard_refusals() == 6);
    /* 6. A looping stray closer: refused every time, recorded 8 times and
     * then every 64th (refusals 7..200: records at 7, 8, 64, 128, 192). */
    for (unsigned i = 0; i < 194; i++) CHECK(close(replacement) == -1);
    CHECK(desk_fd_guard_refusals() == 200 && is_open(replacement));
    desk_fd_unguard(replacement); desk_fd_unguard(display); desk_fd_unguard(input);
    CHECK(!close(replacement) && !close(display) && !close(input));
    printf("fx-picfreeze r2 fd-guard: output=%d display=%d input=%d refusals=%u\n", output, display, input, desk_fd_guard_refusals());
    puts("PASS fx-picfreeze r2: desktop fd guard refuses close/dup2 of its display, input and output (direct and ops pointer), records the caller, rate-limited");
    return 0;
}

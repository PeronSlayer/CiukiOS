/* fx-instexit: apps/desktop/launch_fds.h on real descriptors. The three
 * descriptors of a DOS_PIPE/DOS_RUN request arrive close-on-exec and must be
 * inheritable for the DOS Box's explicit spawn mapping; the kernel's half of
 * the rule (a close-on-exec source is refused, a cleared one is inherited) is
 * tests/host/proc/pipe_test.c pipe_attachments. SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <unistd.h>
#include "../../../apps/desktop/launch_fds.h"
int main(void)
{
    int in[2], out[2];
    assert(!pipe2(in, O_CLOEXEC) && !pipe2(out, O_CLOEXEC));
    /* Standard input, output and error: output twice by two descriptors, as received. */
    int error = fcntl(out[1], F_DUPFD_CLOEXEC, 0); assert(error >= 0);
    int fds[3] = {in[0], out[1], error};
    for (unsigned k = 0; k < 3; k++) assert(fcntl(fds[k], F_GETFD) == FD_CLOEXEC);
    assert(!desk_launch_pipe_inheritable(fds));
    for (unsigned k = 0; k < 3; k++) assert(!fcntl(fds[k], F_GETFD));
    /* The other ends, which the desktop never had, are untouched. */
    assert(fcntl(in[1], F_GETFD) == FD_CLOEXEC && fcntl(out[0], F_GETFD) == FD_CLOEXEC);
    assert(!desk_launch_pipe_inheritable(fds));                 /* already inheritable: no error */
    /* A descriptor that is gone fails the launch with its errno; nothing is closed here. */
    assert(!close(error));
    assert(desk_launch_pipe_inheritable(fds) == EBADF && !fcntl(fds[0], F_GETFD) && !fcntl(fds[1], F_GETFD));
    assert(!close(in[0]) && !close(in[1]) && !close(out[0]) && !close(out[1]));
    puts("PASS fx-instexit launch descriptors: close-on-exec cleared on the three handed ends only, a stale descriptor fails with EBADF, none closed");
    return 0;
}

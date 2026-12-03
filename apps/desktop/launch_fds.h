/* fx-instexit: the descriptors a DOS_PIPE or DOS_RUN request hands over for
 * the DOS program's standard input, output and error. They arrive as message
 * attachments, which the kernel installs close-on-exec (execution-abi.md:
 * "Receipt MUST allocate fresh CLOEXEC fds"), and a close-on-exec descriptor
 * is refused as the source of an explicit spawn mapping
 * (src/kernel/proc/process.c proc_fd_validate: EBADF). The desktop gives them
 * to /Programs/dosbox as 0, 1 and DESK_DOS_PIPE_FD on purpose, so it clears
 * the flag on its three copies first; they stay in the desktop only until the
 * launch job closes them after the spawn. Until fx-instexit no such request
 * reached this point on the kernel (the attachment itself was refused), so
 * the spawn's refusal was never seen. 0, or the errno of the first failure;
 * nothing is closed here (the request's owner still closes all three).
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DESKTOP_LAUNCH_FDS_H
#define CIUKI_DESKTOP_LAUNCH_FDS_H
#include <errno.h>
#include <fcntl.h>
static inline int desk_launch_pipe_inheritable(const int fds[3])
{
    for (unsigned k = 0; k < 3; k++)
        if (fcntl(fds[k], F_SETFD, 0)) return errno ? errno : EBADF;
    return 0;
}
#endif

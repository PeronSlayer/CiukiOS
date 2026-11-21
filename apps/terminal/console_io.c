/* SPDX-License-Identifier: MIT
 * fx-sshcmd: the console front-end's descriptor calls (console.h). Kept apart
 * from the interpreter's headers: on a host build the CiukiOS ABI header and
 * the host's <unistd.h>/<poll.h> define the same names. */
#include <errno.h>
#include <poll.h>
#include <unistd.h>
long term_io_read(int fd, void *p, unsigned long n) { return (long)read(fd, p, n); }
long term_io_write(int fd, const void *p, unsigned long n) { return (long)write(fd, p, n); }
/* 1 when fd is ready (readable, writable with `out`, or hung up), 0 when the
 * timeout passed, -1 on an error. */
int term_io_wait(int fd, int out, int timeout_ms)
{
    struct pollfd q = {fd, (short)(out ? POLLOUT : POLLIN), 0};
    int r = poll(&q, 1, timeout_ms);
    if (r < 0) return errno == EINTR ? 0 : -1;
    return r > 0 && (q.revents & (out ? POLLOUT | POLLHUP | POLLERR : POLLIN | POLLHUP | POLLERR)) ? 1 : 0;
}
int term_io_terminal(int fd) { return isatty(fd); }

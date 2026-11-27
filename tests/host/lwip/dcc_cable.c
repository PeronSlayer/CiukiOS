/* POSIX side of the Direct Cable Connection fixture: the socketpair
 * "null-modem cable" and the two processes. Kept apart from dcc_test.c,
 * whose kernel ABI headers redefine POSIX names. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
int cable_pair(int fds[2]) { return socketpair(AF_UNIX, SOCK_STREAM, 0, fds); }
int cable_fork(void) { fflush(stdout); fflush(stderr); return (int)fork(); }
void cable_exit(int code) { fflush(stdout); _exit(code); }
void cable_close(int fd) { close(fd); }
int cable_wait(int child)
{ int status; if (waitpid((pid_t)child, &status, 0) != (pid_t)child) return -1; return WIFEXITED(status) ? WEXITSTATUS(status) : 128; }
int cable_pid(void) { return (int)getpid(); }
/* Nonblocking transfer: bytes moved, -1 for "try again", -2 for an error. */
int cable_io(int fd, void *bytes, unsigned n, int write)
{
    ssize_t r = write ? send(fd, bytes, n, MSG_DONTWAIT | MSG_NOSIGNAL) : recv(fd, bytes, n, MSG_DONTWAIT);
    if (r < 0) return errno == EAGAIN || errno == EWOULDBLOCK ? -1 : -2;
    if (!r) return write ? -1 : -2;
    return (int)r;
}

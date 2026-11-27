/* Host side of the native standard-stream gate for console_test.c: real
 * POSIX descriptors behind descriptors 0-2 of the modelled PE. Kept apart
 * because the POSIX headers and ciuki/abi.h define the same names.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
int ns_fds[3] = {-1, -1, -1};
unsigned ns_calls, ns_short_writes;
enum { SYS_READ = 30, SYS_WRITE = 31, SYS_CLOSE = 35, SYS_FSTAT = 36, SYS_DUP = 43, SYS_FCNTL = 45, SYS_CHANNEL_PAIR = 62 };   /* ciuki/abi.h CIUKI_SYS_* */
/* Descriptors 0-2 of the modelled PE are ns_fds; higher ones are host
 * descriptors made by the gate itself (pipes, dup). */
int32_t k32_native_host_gate(uint32_t op, uintptr_t ebx, uintptr_t ecx, uint32_t edx)
{
    ns_calls++;
    if (op == SYS_CHANNEL_PAIR) {
        int fds[2]; if (ecx != 1) return -EINVAL;   /* CIUKI_CHANNEL_PIPE */
        if (pipe(fds)) return -errno;
        int32_t *out = (int32_t *)ebx; out[0] = fds[0]; out[1] = fds[1]; return 0;
    }
    uint32_t fd = (uint32_t)ebx; uintptr_t buffer = ecx; uint32_t bytes = edx;
    int host = fd > 2 ? (int)fd : ns_fds[fd];
    if (fd >= 128 || host < 0 || fcntl(host, F_GETFD) < 0) return -EBADF;
    if (op == SYS_DUP) { int copy = dup(host); return copy < 0 ? -errno : copy; }
    if (op == SYS_FCNTL) {
        int r = buffer == 1 ? fcntl(host, F_GETFD) : buffer == 2 ? fcntl(host, F_SETFD, (int)bytes) : -1;
        return r < 0 ? -EINVAL : r;
    }
    if (op == SYS_CLOSE) { if (fd <= 2) ns_fds[fd] = -1; return close(host) ? -errno : 0; }
    if (op == SYS_FSTAT) {
        struct stat st; if (fstat(host, &st)) return -errno;
        uint8_t *out = (uint8_t *)buffer; memset(out, 0, 104);   /* struct ciuki_stat: st_mode at 4 */
        uint32_t mode = S_ISFIFO(st.st_mode) ? 0010000u : S_ISCHR(st.st_mode) ? 0020000u : 0100000u;
        memcpy(out + 4, &mode, 4); return 0;
    }
    if (op == SYS_WRITE && ns_short_writes && bytes > 3) bytes = 3;
    ssize_t r = op == SYS_READ ? read(host, (void *)buffer, bytes) : op == SYS_WRITE ? write(host, (const void *)buffer, bytes) : -1;
    return r < 0 ? -errno : (int32_t)r;
}
void ns_ignore_sigpipe(void) { signal(SIGPIPE, SIG_IGN); }
int ns_pipe(int fds[2]) { return pipe(fds); }
int ns_file(const char *path) { FILE *f = fopen(path, "w+b"); if (!f) return -1; int fd = dup(fileno(f)); fclose(f); return fd; }
long ns_read(int fd, void *p, unsigned n) { return (long)read(fd, p, n); }
long ns_write(int fd, const void *p, unsigned n) { return (long)write(fd, p, n); }
int ns_close(int fd) { return close(fd); }
int ns_cloexec(int fd) { int r = fcntl(fd, F_GETFD); return r < 0 ? -1 : !!(r & FD_CLOEXEC); }
int ns_rewind(int fd) { return lseek(fd, 0, SEEK_SET) == 0 ? 0 : -1; }

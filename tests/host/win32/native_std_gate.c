/* Host side of the native standard-stream gate for console_test.c: real
 * POSIX descriptors behind descriptors 0-2 of the modelled PE. Kept apart
 * because the POSIX headers and ciuki/abi.h define the same names.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
int ns_fds[3] = {-1, -1, -1};
unsigned ns_calls, ns_short_writes;
enum { SYS_READ = 30, SYS_WRITE = 31, SYS_CLOSE = 35, SYS_FSTAT = 36 };   /* ciuki/abi.h CIUKI_SYS_* */
int32_t k32_native_host_gate(uint32_t op, uint32_t fd, uintptr_t buffer, uint32_t bytes)
{
    ns_calls++;
    if (fd > 2 || ns_fds[fd] < 0) return -EBADF;
    int host = ns_fds[fd];
    if (op == SYS_CLOSE) { ns_fds[fd] = -1; return close(host) ? -errno : 0; }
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
int ns_rewind(int fd) { return lseek(fd, 0, SEEK_SET) == 0 ? 0 : -1; }

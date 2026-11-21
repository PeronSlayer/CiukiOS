/* SPDX-License-Identifier: MIT
 * fx-sshcmd: descriptor helpers of terminal_console_test.c, apart from the
 * CiukiOS ABI header (its names clash with the host's <unistd.h>). */
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
int console_test_pipe(int fds[2]) { return pipe(fds); }
long console_test_write(int fd, const void *p, unsigned long n) { return (long)write(fd, p, n); }
int console_test_close(int fd) { return close(fd); }
int console_test_create(const char *path) { return open(path, O_RDWR | O_CREAT | O_TRUNC, 0600); }
int console_test_unlink(const char *path) { return unlink(path); }
/* The whole file behind fd as a NUL-terminated string (malloc'd). */
char *console_test_slurp(int fd)
{
    off_t size = lseek(fd, 0, SEEK_END);
    if (size < 0 || lseek(fd, 0, SEEK_SET) < 0) return NULL;
    char *s = calloc(1, (size_t)size + 1);
    if (s && read(fd, s, (size_t)size) != size) { free(s); return NULL; }
    return s;
}

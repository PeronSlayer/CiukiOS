/* fx-cdread: LD_PRELOAD read() fault for the host build of Dropbear's scp
 * (tests/host/test_sshd.py ScpReadError). A regular file read at or past
 * byte CDREAD_FAIL_AT fails as the CiukiOS kernel fails it once the CD has
 * left the drive (EIO), or with CDREAD_FAIL_MODE=noerrno as -1 without an
 * errno, or with CDREAD_FAIL_MODE=eof as a file that ends early (0).
 * Pipes, sockets and the terminal are never touched.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

ssize_t read(int fd, void *buf, size_t n)
{
    static ssize_t (*real)(int, void *, size_t);
    if (!real) real = (ssize_t (*)(int, void *, size_t))dlsym(RTLD_NEXT, "read");
    const char *at = getenv("CDREAD_FAIL_AT");
    struct stat s;
    if (at && fd > 2 && !fstat(fd, &s) && S_ISREG(s.st_mode)) {
        off_t pos = lseek(fd, 0, SEEK_CUR);
        if (pos >= 0 && (unsigned long long)pos >= strtoull(at, 0, 10)) {
            const char *mode = getenv("CDREAD_FAIL_MODE");
            if (mode && !strcmp(mode, "eof")) return 0;
            errno = mode && !strcmp(mode, "noerrno") ? 0 : EIO;
            return -1;
        }
    }
    return real(fd, buf, n);
}

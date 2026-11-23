/* fx-ota ssh: POSIX functions Dropbear references that the CiukiOS SDK does
 * not provide. Each one is either a no-op that reports success where the
 * concept does not exist on CiukiOS (sessions, resource limits, group lists)
 * or a wrapper over the SDK equivalent. SPDX-License-Identifier: MIT */
#include "ciuki_port.h"
#include <ciuki/runtime.h>
#include <ciuki/abi.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <sys/random.h>
#include <sys/uio.h>
#include <syslog.h>
#include "../../../sdk/private/machine_folders.h" /* fx-folderids */

extern char **environ;

/* Every CiukiOS process is its own group when spawned with NEW_GROUP; there
 * is no controlling terminal to detach from. */
pid_t setsid(void) { return getpid(); }

/* disallow_core(): no core files exist on CiukiOS (the fatal path writes the
 * crash record itself). */
int getrlimit(int resource, struct rlimit *out)
{
    (void)resource;
    if (!out) { errno = EFAULT; return -1; }
    out->rlim_cur = out->rlim_max = 0;
    return 0;
}
int setrlimit(int resource, const struct rlimit *in) { (void)resource; (void)in; return 0; }

int gethostname(char *name, size_t length)
{
    static const char host[] = "ciuki";
    if (!name || length < sizeof(host)) { errno = ENAMETOOLONG; return -1; }
    memcpy(name, host, sizeof(host));
    return 0;
}

int clearenv(void)
{
    if (environ) environ[0] = NULL;
    return 0;
}

/* The account service owns group membership; the credential is fixed at
 * spawn time (the child keeps SYSTEM, design D2). */
int initgroups(const char *user, gid_t group) { (void)user; (void)group; return 0; }

/* access(): existence through stat; FAT has no per-user mode bits, the
 * kernel's security policy decides at open() time. */
int access(const char *path, int mode)
{
    struct stat s;
    (void)mode;
    return stat(path, &s);
}

/* No symbolic links on FAT (sys/stat.h maps stat to ciuki_stat). */
int lstat(const char *path, struct stat *out) { return stat(path, out); }

/* scp -p asks for the original times; FAT timestamps are set through the
 * file-information record, which this port does not drive: accepted. */
int utimes(const char *path, const struct timeval *times) { (void)path; (void)times; return 0; }

/* The pty emulation answers TIOCGWINSZ for the session (progress meters);
 * everything else is ENOTTY like on a pipe. */
int ioctl(int fd, unsigned long request, ...)
{
    (void)fd; (void)request;
    errno = ENOTTY;
    return -1;
}

/* Kernel entropy source: getentropy() delivers at most 256 bytes per call
 * and EAGAIN until the pool is seeded (sdk/libciuki/entropy.c). */
ssize_t getrandom(void *buffer, size_t length, unsigned flags)
{
    uint8_t *at = buffer;
    size_t done = 0;
    while (done < length) {
        size_t take = length - done > 256 ? 256 : length - done;
        if (getentropy(at + done, take)) {
            if (errno == EAGAIN && !(flags & GRND_NONBLOCK)) { usleep(10000); continue; }
            return done ? (ssize_t)done : -1;
        }
        done += take;
    }
    return (ssize_t)done;
}

/* Gather into one write: the kernel pipe makes writes of up to 4096 bytes
 * atomic and sockets take 32 KiB per call; a short write is reported as is. */
ssize_t writev(int fd, const struct iovec *iov, int count)
{
    if (count < 0 || count > IOV_MAX) { errno = EINVAL; return -1; }
    size_t total = 0;
    for (int i = 0; i < count; i++) total += iov[i].iov_len;
    if (count == 1) return write(fd, iov[0].iov_base, iov[0].iov_len);
    uint8_t *flat = malloc(total ? total : 1);
    if (!flat) { errno = ENOMEM; return -1; }
    size_t at = 0;
    for (int i = 0; i < count; i++) { memcpy(flat + at, iov[i].iov_base, iov[i].iov_len); at += iov[i].iov_len; }
    ssize_t r = write(fd, flat, total);
    int saved = errno;
    free(flat);
    errno = saved;
    return r;
}

/* No reverse DNS on the service (DO_HOST_LOOKUP 0). */
struct hostent *gethostbyaddr(const void *address, socklen_t length, int family)
{
    (void)address; (void)length; (void)family;
    return NULL;
}

/* DISABLE_SYSLOG keeps these out of Dropbear's paths; linked for safety. */
void openlog(const char *ident, int option, int facility) { (void)ident; (void)option; (void)facility; }
void closelog(void) {}
void syslog(int priority, const char *format, ...)
{
    char text[256];
    va_list ap;
    va_start(ap, format);
    vsnprintf(text, sizeof(text), format, ap);
    va_end(ap);
    ciuki_ssh_log_line(priority, text);
}

void ciuki_ssh_prepare_folders(void)
{
    /* fx-folderids: the SECURITY and SETTINGS folders by ID. */
    char a[96], b[96];
    mkdir(ciuki_machine_path(CIUKI_FOLDER_SECURITY, "/System/Security", a, sizeof(a)), 0700);
    mkdir(ciuki_machine_path(CIUKI_FOLDER_SECURITY, "/System/Security/SSH", b, sizeof(b)), 0700);
    mkdir(ciuki_settings_path("/System/Settings", a, sizeof(a)), 0755);
    mkdir(ciuki_settings_path("/System/Settings/SSH", b, sizeof(b)), 0755);
}

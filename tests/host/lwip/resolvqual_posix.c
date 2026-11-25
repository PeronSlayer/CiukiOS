/* POSIX side of the fx-resolvqual CiukiOS endpoint (resolvqual_test.c): the
 * TAP device that carries the lwIP Ethernet port onto the namespace bridge,
 * the command channel and the host files that stand for the CiukiOS
 * settings folder (HOSTS, LMHOSTS and its #INCLUDE files). Kept apart
 * because the kernel ABI headers redefine POSIX names.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <strings.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <net/if.h>
#include <linux/if_tun.h>
int tap_open(const char *name)
{
    int fd = open("/dev/net/tun", O_RDWR | O_CLOEXEC); if (fd < 0) return -1;
    struct ifreq r; memset(&r, 0, sizeof(r)); r.ifr_flags = IFF_TAP | IFF_NO_PI;
    snprintf(r.ifr_name, sizeof(r.ifr_name), "%s", name);
    if (ioctl(fd, TUNSETIFF, &r) < 0) { close(fd); return -1; }
    return fd;
}
int tap_read(int fd, void *b, unsigned n, int ms)
{
    struct pollfd q = {.fd = fd, .events = POLLIN};
    if (poll(&q, 1, ms) <= 0) return 0;
    ssize_t r = read(fd, b, n); return r < 0 ? 0 : (int)r;
}
int tap_write(int fd, const void *b, unsigned n) { return write(fd, b, n) == (ssize_t)n ? 0 : -1; }
/* One command line from stdin, without the newline; 0 at end of input. */
int command_line(char *out, unsigned size)
{
    if (!fgets(out, (int)size, stdin)) return 0;
    out[strcspn(out, "\r\n")] = 0; return 1;
}
static pthread_mutex_t say_lock = PTHREAD_MUTEX_INITIALIZER;
void say(const char *text)
{
    pthread_mutex_lock(&say_lock);
    fputs(text, stdout); fputc('\n', stdout); fflush(stdout);
    pthread_mutex_unlock(&say_lock);
}
/* The CiukiOS system folder of the model: /system/settings/<file> and the
 * drive paths of LMHOSTS #INCLUDE lines map below RESOLVQUAL_ROOT. */
/* FAT names are case-insensitive: each component is matched without case
 * below the root, as the system drive answers C:\SYSTEM\SETTINGS\LMHOSTS. */
int host_open(const char *path)
{
    const char *root = getenv("RESOLVQUAL_ROOT");
    if (!root || !path || path[0] != '/' || strstr(path, "..")) return -1;
    char full[512]; snprintf(full, sizeof(full), "%s", root);
    for (const char *p = path; *p;) {
        while (*p == '/') p++;
        if (!*p) break;
        size_t n = strcspn(p, "/"); char part[256];
        if (n >= sizeof(part)) return -1;
        memcpy(part, p, n); part[n] = 0; p += n;
        DIR *d = opendir(full); if (!d) return -1;
        struct dirent *e; const char *match = NULL;
        while ((e = readdir(d))) if (!strcasecmp(e->d_name, part)) { match = e->d_name; break; }
        size_t used = strlen(full);
        if (!match || used + 1 + strlen(match) >= sizeof(full)) { closedir(d); return -1; }
        snprintf(full + used, sizeof(full) - used, "/%s", match); closedir(d);
    }
    return open(full, O_RDONLY | O_CLOEXEC);
}
int host_read(int fd, void *b, unsigned n) { ssize_t r = read(fd, b, n); return r < 0 ? -1 : (int)r; }
void host_close(int fd) { close(fd); }
void quit_now(int code) { fflush(stdout); _exit(code); }
/* netbios_runtime.c's contiguous allocator (fs_port.h, FS_HOST). */
void *fs_contig_alloc(size_t n) { return calloc(1, n); }
void fs_contig_free(void *p, size_t n) { (void)n; free(p); }

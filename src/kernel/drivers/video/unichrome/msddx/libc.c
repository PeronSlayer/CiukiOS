/* The modesetting DDX's private C library names on the native server
 * (PATCHES.md of the release import, part 3 item 2). SPDX-License-Identifier: MIT */
#include "native_libc.h"
#include "xddx.h"
#include "xddx_io.h"
#include "xf86drm.h"
#include <stdarg.h>
const char *xddx_drm_getenv(const char *name) { (void)name; return NULL; } /* no KMSDEVICE */
FILE *xddx_drm_fopen(const char *path, const char *mode)
{ (void)path; (void)mode; return NULL; }
static void log_line(const char *format, ...)
{
    va_list args; va_start(args, format);
    xddx_current->sv->log(xddx_current->sv->ctx, format, args);
    va_end(args);
}
/* stderr to the server's log, formatted here by the server's formatter
 * (xddx xserver.c vsnprintf), so that the log service receives "%s" and a
 * finished line, as from the server's own messages (chrome9_owner.c
 * ddx_log). */
int xddx_drm_fprintf(FILE *stream, const char *format, ...)
{
    (void)stream;
    if (!xddx_current || !xddx_current->sv->log) return 0;
    char line[160];
    va_list args; va_start(args, format);
    int n = vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    log_line("%s", line);
    return n;
}
long xddx_drm_strtol(const char *s, char **end, int base)
{ return (long)xddx_strtoul(s, end, base); }
void xddx_drm_qsort(void *data, size_t n, size_t size, int (*compare)(const void *, const void *))
{
    if (!data || !size || !compare || n > (size_t)-1 / size) return;
    unsigned char *base = data;
    for (size_t i = 1; i < n; i++)
        for (size_t j = i; j && compare(base + (j - 1) * size, base + j * size) > 0; j--)
            for (size_t k = 0; k < size; k++) {
                unsigned char v = base[(j - 1) * size + k];
                base[(j - 1) * size + k] = base[j * size + k]; base[j * size + k] = v;
            }
}
/* open_hw's device node (driver.c): KMSDEVICE is unset, so the release
 * opens "/dev/dri/card0", the module's primary node; probe_hw_pci then
 * checks its bus id. Any other path names no device here. */
int msddx_open_node(const char *path, int flags, ...)
{
    if (!path || strcmp(path, "/dev/dri/card0") || (flags & 3) != 2 /* O_RDWR */) {
        errno = 2; return -1;
    }
    return drmOpen(NULL, NULL);
}
int msddx_close_node(int fd) { return drmClose(fd); }
/* asprintf in the server's allocation domain (the caller frees it with the
 * release's free, which config.h binds to that domain). */
int msddx_asprintf(char **out, const char *format, ...)
{
    if (!out || !format) return -1;
    *out = NULL;
    va_list args; va_start(args, format);
    char probe[2];
    int n = vsnprintf(probe, sizeof(probe), format, args);
    va_end(args);
    if (n < 0) return -1;
    char *s = malloc((size_t)n + 1);
    if (!s) return -1;
    va_start(args, format); vsnprintf(s, (size_t)n + 1, format, args); va_end(args);
    *out = s; return n;
}

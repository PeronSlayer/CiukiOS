/* Private libdrm runtime. SPDX-License-Identifier: MIT */
#include "native_libc.h"
#include "xddx.h"
#include "xddx_io.h"
const char *xddx_drm_getenv(const char *name) { (void)name; return NULL; }
FILE *xddx_drm_fopen(const char *path, const char *mode)
{ (void)path; (void)mode; return NULL; } /* no writable debug stream in the kernel */
int xddx_drm_fprintf(FILE *stream, const char *format, ...)
{
    (void)stream;
    if (!xddx_current || !xddx_current->sv->log) return 0;
    va_list args; va_start(args, format);
    xddx_current->sv->log(xddx_current->sv->ctx, format, args);
    va_end(args); return 0;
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

/* C/POSIX transport for native BO libraries. No GPU algorithms. MIT. */
#include "xddx_libdrm.h"
#include "xddx_dri.h"
#include <stdarg.h>
#include <stdint.h>
static int ready(void)
{
    return xddx_current && xddx_current->sv && xddx_current->sv->drm &&
           xddx_current->sv->drm->fatal && xddx_current->sv->now_us;
}
void *xddx_libdrm_malloc(size_t n) { return ready() ? xddx_malloc(n) : NULL; }
void *xddx_libdrm_calloc(size_t n, size_t size) { return ready() ? xddx_calloc(n, size) : NULL; }
void *xddx_libdrm_realloc(void *old, size_t n)
{
    /* The retained Intel callers overwrite the live validation-array
     * pointer without checking realloc. Unwind before that assignment on
     * failure, retaining the old array and every GEM reference. */
    void *p = ready() ? xddx_realloc_c(old, n) : NULL;
    if (!p && n) xddx_libdrm_abort();
    return p;
}
void xddx_libdrm_abort(void)
{
    /* All library objects require ready() at construction and retain that
     * server/provider through final release. The provider owns the scope. */
    if (!xddx_current->fault) xddx_current->fault = "xddx_bo_library_fault";
    xddx_current->sv->drm->fatal(xddx_current->sv->drm_ctx, -5);
}
int xddx_mutex_init(pthread_mutex_t *m, const void *attributes)
{
    if (!ready() || !m || attributes) return 22;
    *m = (pthread_mutex_t){ .owner = xddx_current };
    return 0;
}
int xddx_mutex_lock(pthread_mutex_t *m)
{
    if (!m || m->owner != xddx_current || m->held) xddx_libdrm_abort();
    m->held = 1; return 0;
}
int xddx_mutex_unlock(pthread_mutex_t *m)
{
    if (!m || m->owner != xddx_current || !m->held) xddx_libdrm_abort();
    m->held = 0; return 0;
}
int xddx_mutex_destroy(pthread_mutex_t *m)
{
    if (!m || m->owner != xddx_current || m->held) xddx_libdrm_abort();
    m->owner = NULL; return 0;
}
const char *xddx_libdrm_getenv(const char *name)
{
    return name && xddx_current && xddx_current->sv->environment ?
        xddx_current->sv->environment(xddx_current->sv->ctx, name) : NULL;
}
int xddx_libdrm_clock_gettime(int clock, struct timespec *t)
{
    if (!ready() || !t || clock != CLOCK_MONOTONIC) { *xddx_errno_location() = 22; return -1; }
    uint64_t us = xddx_current->sv->now_us(xddx_current->sv->ctx);
    t->tv_sec = (long)(us / 1000000); t->tv_nsec = (long)(us % 1000000) * 1000;
    return 0;
}
/* Native kernel DDX callbacks have no process credential transition. */
unsigned xddx_libdrm_getuid(void) { return 0; }
int xddx_libdrm_ioctl(int fd, unsigned long command, ...)
{
    va_list ap; va_start(ap, command); void *arg = va_arg(ap, void *); va_end(ap);
    return drmIoctl(fd, command, arg);
}
int xddx_libdrm_printf(const char *format, ...)
{
    va_list ap; va_start(ap, format);
    int ret = xddx_vfprintf(XDDX_STDOUT, format, ap); va_end(ap); return ret;
}
int xddx_libdrm_pci_init(void)
{ return xddx_current && xddx_current->sv->pci_at && xddx_current->sv->pci_read ? 0 : -19; }
void xddx_libdrm_pci_fini(void) { } /* the borrowed catalogue owns no separate PCI session */
int xddx_libdrm_pci_probe(struct pci_device *device)
{
    if (!device || xddx_libdrm_pci_init()) return -19;
    return pci_device_find_by_slot(device->domain, device->bus, device->dev, device->func) == device ? 0 : -19;
}

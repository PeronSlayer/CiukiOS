/* fx-gpumerge round 6: the ATI KMS composition's DRM file operations for
 * the server's one libdrm core (xddx/drm.c, xf86drm.c 2.4.110), over the
 * bound RADEON.CKM primary-file transport (radeon_kms/ddx_transport.h).
 * It replaces the composition's private xf86drm.c copy: drmOpen, drmIoctl,
 * mmap, events and the rest are the shared core's; this file only binds a
 * generation's transport and serves struct xddx_drm_ops.
 * SPDX-License-Identifier: MIT */
#include "radeon_drm_platform.h"
#include "xf86drm.h"
#include "radeon_drm.h"
#include "radeon_drm_native.h"
#include "xddx_drm.h"
#include "../../../src/kernel/drivers/video/radeon_kms/ddx_transport.h"
#include <limits.h>
static struct xddx *bound_server;
static unsigned int bound_pid, bound_generation;

void ciuki_radeon_drm_qsort(void *data, size_t count, size_t bytes,
                           int (*compare)(const void *, const void *))
{
    /* Native atomic requests contain only a small property vector. This
     * in-place insertion sort allocates nothing and uses no recursion. */
    if (!data || !bytes || !compare || count > SIZE_MAX / bytes) return;
    unsigned char *base = data;
    for (size_t i = 1; i < count; i++)
        for (size_t j = i; j && compare(base + (j - 1) * bytes, base + j * bytes) > 0; j--)
            for (size_t k = 0; k < bytes; k++) {
                unsigned char v = base[(j - 1) * bytes + k];
                base[(j - 1) * bytes + k] = base[j * bytes + k];
                base[j * bytes + k] = v;
            }
}
int ciuki_radeon_drm_fprintf(void *stream, const char *format, ...)
{
    (void)stream;
    if (!xddx_current || !xddx_current->sv->log) return 0;
    va_list args;
    va_start(args, format);
    (xddx_current->sv->log)(xddx_current->sv->ctx, format, args);
    va_end(args);
    return 0;
}

static int bound(void) { return bound_server && bound_server == xddx_current && !bound_server->fault; }
static int token(void *file) { return (int)(intptr_t)file; }
static int bus_matches(const char *busid)
{
    if (!busid) return 0;
    char expected[40];
    const struct xddx_pci *p = &bound_server->pci;
    snprintf(expected, sizeof(expected), "pci:%04x:%02x:%02x.%d", p->domain, p->bus, p->dev, p->func);
    return !strcmp(expected, busid);
}
/* drmOpen(name, busid) and drmCheckModesettingSupported(busid): the bound
 * device under its kernel driver name, or by bus id alone. */
static int open_file(void *ctx, const char *name, const char *busid, void **file)
{
    (void)ctx;
    if (!bound() || (name && strcmp(name, "radeon")) || !bus_matches(busid)) return -19;
    int fd = radeon_kms_ddx_open(bound_pid, bound_generation);
    if (fd < 0) return fd;
    *file = (void *)(intptr_t)fd;
    return 0;
}
static int close_file(void *ctx, void *file) { (void)ctx; return radeon_kms_ddx_close(token(file)); }
static int ioctl_file(void *ctx, void *file, uint32_t command, void *argument, uint32_t bytes)
{
    (void)ctx; (void)bytes;
    return radeon_kms_ddx_ioctl(token(file), command, argument);
}
/* Every view is a leased BO view of the offset GEM_MMAP published (any of
 * the handles that map it): its lease is its identity at release. */
struct view { unsigned int lease; void *address; size_t bytes; };
static int map_file(void *ctx, void *file, uint64_t offset, size_t bytes, void **address, void **lease)
{
    (void)ctx;
    /* The shared core can retain this lease beyond screen teardown. */
    struct view *v = xddx_global_alloc(sizeof(*v), 1);
    if (!v) return -12;
    int e = 0;
    v->address = radeon_kms_ddx_map_bo(token(file), 0, offset, bytes, &v->lease, &e);
    if (!v->address) { xfree(v); return e ? e : -5; }
    v->bytes = bytes;
    *address = v->address;
    *lease = v;
    return 0;
}
static int unmap_file(void *ctx, void *lease)
{
    (void)ctx;
    struct view *v = lease;
    int e = radeon_kms_ddx_unmap_bo(v->lease, v->address, v->bytes);
    if (!e) xfree(v);
    return e;
}
static long read_file(void *ctx, void *file, void *buffer, size_t bytes)
{
    (void)ctx;
    return radeon_kms_ddx_read(token(file), buffer, bytes > UINT_MAX ? UINT_MAX : (unsigned int)bytes);
}
const struct xddx_drm_ops ciuki_radeon_drm_ops = {
    .open = open_file, .close = close_file, .ioctl = ioctl_file,
    .map = map_file, .unmap = unmap_file, .read = read_file,
};
int ciuki_radeon_drm_transport_fd(int fd)
{
    void *file = xddx_drm_file_of(fd);
    return file ? token(file) : -9;
}

int ciuki_radeon_drm_begin(unsigned int pid, unsigned int generation)
{
    if (!xddx_current || !generation || xddx_current->fault) return -22;
    if (bound_server) return -16;
    if (xddx_current->sv->drm != &ciuki_radeon_drm_ops) return -22;
    /* Prove a genuine KMS provider first; opening/closing a real primary
     * neither commits a mode nor publishes a DDX screen. */
    int fd = radeon_kms_ddx_open(pid, generation);
    if (fd < 0) return fd;
    int e = radeon_kms_ddx_close(fd);
    if (e) return e;
    bound_server = xddx_current;
    bound_pid = pid;
    bound_generation = generation;
    return 0;
}
int ciuki_radeon_drm_end(void)
{
    if (!bound_server || bound_server != xddx_current) return -22;
    /* The module ends the generation only with no file left, and it
     * refuses to close a file while a view remains. */
    int e = radeon_kms_ddx_end(bound_generation);
    if (e) return e;
    bound_server = NULL;
    bound_pid = bound_generation = 0;
    return 0;
}
/* Linux do_exit: exit_mm (every mapping the process still has, here the
 * module's BO views) before exit_files (drm_release of every DRM file it
 * still holds), as the shared core releases them (xddx_drm_fini), then the
 * generation's lease. A refusal stops at the first failure and keeps the
 * rest for a retry. */
int ciuki_radeon_drm_exit(void)
{
    if (!bound_server || bound_server != xddx_current) return -22;
    int e = xddx_drm_fini(bound_server);
    return e ? e : ciuki_radeon_drm_end();
}
int ciuki_radeon_drm_event_ready(int fd)
{
    if (!bound()) return -19;
    int t = ciuki_radeon_drm_transport_fd(fd);
    return t < 0 ? t : radeon_kms_ddx_ready(t);
}

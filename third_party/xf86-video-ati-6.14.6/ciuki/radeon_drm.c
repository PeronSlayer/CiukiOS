/* libdrm 2.4.110 OS service bindings for the native KMS DDX.
 * The actual ioctl, authentication, mappings and events belong to the
 * bound Radeon KMS module. SPDX-License-Identifier: MIT */
#include "radeon_drm_platform.h"
#include "xf86drm.h"
#include "radeon_drm.h"
#include "radeon_drm_native.h"
#include "../../../src/kernel/drivers/video/radeon_kms/ddx_transport.h"
#include <limits.h>
#include <errno.h>
#undef errno
#define errno (*xddx_errno_location())
static struct xddx *bound_server;
static unsigned int bound_pid, bound_generation;
/* What the server process holds of the module, for its exit (design 21.23):
 * the DRM files drmOpen returned and the views mmap/bo_map created. Bounded
 * as the module's own tables (ddx_transport.c DDX_FILES/DDX_MAPS); a full
 * table refuses before anything is opened or mapped. */
#define EXIT_FILES 8
#define EXIT_VIEWS 128
static int exit_files[EXIT_FILES];
static struct { void *address; size_t bytes; unsigned lease; } exit_views[EXIT_VIEWS];
static int file_slot(int fd)
{
    for (unsigned i = 0; i < EXIT_FILES; i++) if (exit_files[i] == fd) return (int)i;
    return -1;
}
static int view_slot(const void *address, size_t bytes, unsigned lease)
{
    for (unsigned i = 0; i < EXIT_VIEWS; i++)
        if (exit_views[i].address == address && exit_views[i].bytes == bytes && exit_views[i].lease == lease)
            return (int)i;
    return -1;
}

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

int ciuki_radeon_drm_begin(unsigned int pid, unsigned int generation)
{
    if (!xddx_current || !generation || xddx_current->fault) return -22;
    if (bound_server) return -16;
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
    int e = radeon_kms_ddx_end(bound_generation);
    if (e) return e;
    /* The module ended the generation only with no file left, and it
     * refuses to close a file while a view remains: nothing recorded is
     * still held (a file or view released outside these wrappers). */
    memset(exit_files, 0, sizeof(exit_files));
    memset(exit_views, 0, sizeof(exit_views));
    bound_server = NULL;
    bound_pid = bound_generation = 0;
    return 0;
}
/* Linux do_exit: exit_mm (every mapping the process still has, here the
 * module's BO views) before exit_files (drm_release of every DRM file it
 * still holds), then the generation's lease. A refusal (a retained front
 * lease, a quarantined device) stops at the first failure and keeps the
 * rest for a retry. */
int ciuki_radeon_drm_exit(void)
{
    if (!bound_server || bound_server != xddx_current) return -22;
    for (unsigned i = 0; i < EXIT_VIEWS; i++) if (exit_views[i].address) {
        int e = exit_views[i].lease ?
            radeon_kms_ddx_unmap_bo(exit_views[i].lease, exit_views[i].address, exit_views[i].bytes) :
            radeon_kms_ddx_unmap(exit_views[i].address, exit_views[i].bytes);
        if (e) return e;
        memset(&exit_views[i], 0, sizeof(exit_views[i]));
    }
    for (unsigned i = 0; i < EXIT_FILES; i++) if (exit_files[i]) {
        int e = radeon_kms_ddx_close(exit_files[i]);
        if (e) return e;
        exit_files[i] = 0;
    }
    return ciuki_radeon_drm_end();
}
int ciuki_radeon_drm_event_ready(int fd)
{
    if (!bound_server || bound_server != xddx_current || bound_server->fault) return -19;
    return radeon_kms_ddx_ready(fd);
}
static int bus_matches(const char *busid)
{
    if (!bound_server || bound_server != xddx_current || !busid) return 0;
    char expected[40];
    struct xddx_pci *p = &bound_server->pci;
    snprintf(expected, sizeof(expected), "pci:%04x:%02x:%02x.%d", p->domain, p->bus, p->dev, p->func);
    return !strcmp(expected, busid);
}
int drmOpen(const char *name, const char *busid)
{
    if (!name || strcmp(name, "radeon") || !bus_matches(busid) || bound_server->fault) {
        errno = 19; return -1;
    }
    int slot = file_slot(0);
    if (slot < 0) { errno = 24; return -1; }
    int fd = radeon_kms_ddx_open(bound_pid, bound_generation);
    if (fd < 0) { errno = -fd; return -1; }
    exit_files[slot] = fd;
    return fd;
}
int drmCheckModesettingSupported(const char *busid)
{
    if (!bus_matches(busid) || bound_server->fault) return -19;
    int fd = radeon_kms_ddx_open(bound_pid, bound_generation);
    if (fd < 0) return fd;
    return radeon_kms_ddx_close(fd);
}
char *drmGetDeviceNameFromFd(int fd)
{
    if (radeon_kms_ddx_master(fd) < 0) { errno = 9; return NULL; }
    /* DRI2's device name is descriptive only; drmOpen uses the bound
     * bus identity above, never opens this string as a host pathname. */
    return xstrdup("/dev/dri/card0");
}
int drmSetInterfaceVersion(int fd, drmSetVersionPtr version)
{ return drmIoctl(fd, DRM_IOCTL_SET_VERSION, version) ? -errno : 0; }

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
void drmMsg(const char *format, ...)
{
    if (!xddx_current || !xddx_current->sv->log) return;
    va_list args;
    va_start(args, format);
    (xddx_current->sv->log)(xddx_current->sv->ctx, format, args);
    va_end(args);
}

int drmIoctl(int fd, unsigned long command, void *data)
{
    int e = radeon_kms_ddx_ioctl(fd, command, data);
    if (e < 0) { errno = -e; return -1; }
    return e;
}
static int command(int fd, unsigned long index, void *data, unsigned long bytes, unsigned int direction)
{
    if (index > 0xffu - DRM_COMMAND_BASE || bytes > 0x3fffu) { errno = 22; return -22; }
    unsigned long q = DRM_IOC(direction, DRM_IOCTL_BASE, DRM_COMMAND_BASE + index, bytes);
    return drmIoctl(fd, q, data) ? -errno : 0;
}
int drmCommandNone(int fd, unsigned long index) { return command(fd, index, NULL, 0, 0); }
int drmCommandRead(int fd, unsigned long index, void *data, unsigned long bytes)
{ return command(fd, index, data, bytes, DRM_IOC_READ); }
int drmCommandWrite(int fd, unsigned long index, void *data, unsigned long bytes)
{ return command(fd, index, data, bytes, DRM_IOC_WRITE); }
int drmCommandWriteRead(int fd, unsigned long index, void *data, unsigned long bytes)
{ return command(fd, index, data, bytes, DRM_IOC_READ | DRM_IOC_WRITE); }
void *drmMalloc(int bytes) { return bytes > 0 ? xcalloc(1, (unsigned int)bytes) : NULL; }
void drmFree(void *p) { xfree(p); }
void drmFreeVersion(drmVersionPtr v)
{
    if (!v) return;
    xfree(v->name); xfree(v->date); xfree(v->desc); xfree(v);
}
drmVersionPtr drmGetVersion(int fd)
{
    drm_version_t q = {0};
    drmVersionPtr v = NULL;
    if (drmIoctl(fd, DRM_IOCTL_VERSION, &q) ||
        q.name_len >= INT_MAX || q.date_len >= INT_MAX || q.desc_len >= INT_MAX) return NULL;
    q.name = xcalloc(1, q.name_len + 1);
    q.date = xcalloc(1, q.date_len + 1);
    q.desc = xcalloc(1, q.desc_len + 1);
    if (!q.name || !q.date || !q.desc) goto out;
    if (drmIoctl(fd, DRM_IOCTL_VERSION, &q)) goto out;
    v = xcalloc(1, sizeof(*v));
    if (!v) goto out;
    *v = (drmVersion){.version_major = q.version_major, .version_minor = q.version_minor,
        .version_patchlevel = q.version_patchlevel,
        .name_len = q.name_len, .date_len = q.date_len, .desc_len = q.desc_len,
        .name = q.name, .date = q.date, .desc = q.desc};
    return v;
out:
    xfree(q.name); xfree(q.date); xfree(q.desc);
    return NULL;
}
drmVersionPtr drmGetLibVersion(int fd)
{
    (void)fd;
    drmVersionPtr v = xcalloc(1, sizeof(*v));
    /* xf86drm.c's interface version, distinct from package 2.4.110. */
    if (v) { v->version_major = 1; v->version_minor = 3; v->version_patchlevel = 0; }
    return v;
}
int drmSetMaster(int fd) { return drmIoctl(fd, DRM_IOCTL_SET_MASTER, NULL); }
int drmDropMaster(int fd) { return drmIoctl(fd, DRM_IOCTL_DROP_MASTER, NULL); }
int drmGetMagic(int fd, drm_magic_t *magic)
{
    drm_auth_t auth = {0};
    if (!magic) return -22;
    *magic = 0;
    if (drmIoctl(fd, DRM_IOCTL_GET_MAGIC, &auth)) return -errno;
    *magic = auth.magic;
    return 0;
}
int drmAuthMagic(int fd, drm_magic_t magic)
{
    drm_auth_t auth = {.magic = magic};
    return drmIoctl(fd, DRM_IOCTL_AUTH_MAGIC, &auth) ? -errno : 0;
}
int drmIsMaster(int fd)
{
    int e = radeon_kms_ddx_master(fd);
    if (e < 0) { errno = -e; return 0; }
    return e;
}
int drmClose(int fd)
{
    int e = radeon_kms_ddx_close(fd);
    if (e) { errno = -e; return -1; }
    int slot = fd > 0 ? file_slot(fd) : -1;
    if (slot >= 0) exit_files[slot] = 0;
    return 0;
}
int drmCloseBufferHandle(int fd, uint32_t handle)
{
    struct drm_gem_close q = {.handle = handle};
    return drmIoctl(fd, DRM_IOCTL_GEM_CLOSE, &q);
}
int drmGetCap(int fd, uint64_t capability, uint64_t *value)
{
    if (!value) { errno = 22; return -1; }
    struct drm_get_cap q = {.capability = capability};
    int e = drmIoctl(fd, DRM_IOCTL_GET_CAP, &q);
    if (!e) *value = q.value;
    return e;
}
int drmPrimeHandleToFD(int fd, uint32_t handle, uint32_t flags, int *prime_fd)
{
    if (!prime_fd) { errno = 22; return -1; }
    struct drm_prime_handle q = {.handle = handle, .flags = flags};
    int e = drmIoctl(fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &q);
    if (!e) *prime_fd = q.fd;
    return e;
}
int drmPrimeFDToHandle(int fd, int prime_fd, uint32_t *handle)
{
    if (!handle) { errno = 22; return -1; }
    struct drm_prime_handle q = {.fd = prime_fd};
    int e = drmIoctl(fd, DRM_IOCTL_PRIME_FD_TO_HANDLE, &q);
    if (!e) *handle = q.handle;
    return e;
}
void *ciuki_radeon_drm_mmap(void *address, size_t bytes, int protection, int flags, int fd, int64_t offset)
{
    if (address || offset < 0 || protection != (PROT_READ | PROT_WRITE) || flags != MAP_SHARED) {
        errno = 22; return MAP_FAILED;
    }
    int slot = view_slot(NULL, 0, 0), e = 0;
    if (slot < 0) { errno = 12; return MAP_FAILED; }
    void *p = radeon_kms_ddx_map(fd, (uint64_t)offset, bytes, &e);
    if (!p) { errno = -e; return MAP_FAILED; }
    exit_views[slot].address = p; exit_views[slot].bytes = bytes; exit_views[slot].lease = 0;
    return p;
}
int ciuki_radeon_drm_munmap(void *address, size_t bytes)
{
    int e = radeon_kms_ddx_unmap(address, bytes);
    if (e) { errno = -e; return -1; }
    int slot = address ? view_slot(address, bytes, 0) : -1;
    if (slot >= 0) memset(&exit_views[slot], 0, sizeof(exit_views[slot]));
    return 0;
}
void *ciuki_radeon_drm_bo_map(int fd, unsigned handle, uint64_t offset, size_t bytes, unsigned *lease)
{
    int slot = view_slot(NULL, 0, 0), e = 0;
    if (slot < 0) { errno = 12; if (lease) *lease = 0; return MAP_FAILED; }
    void *address = radeon_kms_ddx_map_bo(fd, handle, offset, bytes, lease, &e);
    if (!address) { errno = -e; return MAP_FAILED; }
    exit_views[slot].address = address; exit_views[slot].bytes = bytes; exit_views[slot].lease = *lease;
    return address;
}
int ciuki_radeon_drm_bo_unmap(unsigned lease, void *address, size_t bytes)
{
    int e = radeon_kms_ddx_unmap_bo(lease, address, bytes);
    if (e) { errno = -e; return -1; }
    int slot = lease ? view_slot(address, bytes, lease) : -1;
    if (slot >= 0) memset(&exit_views[slot], 0, sizeof(exit_views[slot]));
    return 0;
}
int drmHandleEvent(int fd, drmEventContextPtr ctx)
{
    /* Same event callbacks as xf86drmMode.c, with bounded native read and
     * record validation. memcpy keeps wire alignment independent of LP64. */
    unsigned char buffer[2048];
    if (!ctx) { errno = 22; return -1; }
    int bytes = radeon_kms_ddx_read(fd, buffer, sizeof(buffer));
    if (bytes < 0) { errno = -bytes; return -1; }
    for (unsigned int offset = 0; offset < (unsigned int)bytes;) {
        struct drm_event e;
        if (sizeof(e) > (unsigned int)bytes - offset) { errno = 22; return -1; }
        memcpy(&e, buffer + offset, sizeof(e));
        if (e.length < sizeof(e) || e.length > (unsigned int)bytes - offset) { errno = 22; return -1; }
        if (e.type == DRM_EVENT_VBLANK || e.type == DRM_EVENT_FLIP_COMPLETE) {
            struct drm_event_vblank v;
            if (e.length < sizeof(v)) { errno = 22; return -1; }
            memcpy(&v, buffer + offset, sizeof(v));
            void *data = (void *)(uintptr_t)v.user_data;
            if (e.type == DRM_EVENT_VBLANK) {
                if (ctx->version >= 1 && ctx->vblank_handler)
                    ctx->vblank_handler(fd, v.sequence, v.tv_sec, v.tv_usec, data);
            } else if (ctx->version >= 3 && ctx->page_flip_handler2)
                ctx->page_flip_handler2(fd, v.sequence, v.tv_sec, v.tv_usec, v.crtc_id, data);
            else if (ctx->version >= 2 && ctx->page_flip_handler)
                ctx->page_flip_handler(fd, v.sequence, v.tv_sec, v.tv_usec, data);
        } else if (e.type == DRM_EVENT_CRTC_SEQUENCE) {
            struct drm_event_crtc_sequence v;
            if (e.length < sizeof(v)) { errno = 22; return -1; }
            memcpy(&v, buffer + offset, sizeof(v));
            if (ctx->version >= 4 && ctx->sequence_handler)
                ctx->sequence_handler(fd, v.sequence, v.time_ns, v.user_data);
        }
        offset += e.length;
    }
    return 0;
}

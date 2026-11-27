/* libdrm file personality over display-owner leases, based on xf86drm.c
 * 2.4.110. No process descriptors or second hardware owner.
 * SPDX-License-Identifier: MIT */
#include "xddx_dri.h"
#include "xddx_drm.h"
#include "xddx_objects.h"
#include <string.h>
#include <stdio.h>

struct xddx_drm_file {
    struct xddx_drm_file *next;
    void *file;
    int fd;
    unsigned maps;
};
struct xddx_drm_map {
    struct xddx_drm_map *next;
    struct xddx_drm_file *file;
    void *address, *lease;
    size_t bytes;
};
static int fail(int error) { *xddx_errno_location() = error < 0 ? -error : error; return -1; }
static const struct xddx_drm_ops *ops(void)
{ return xddx_current && xddx_current->sv ? xddx_current->sv->drm : NULL; }
int xddx_drm_available(void)
{
    const struct xddx_drm_ops *o = ops();
    return o && o->open && o->close && o->ioctl && o->map && o->unmap && o->read;
}
static struct xddx_drm_file *lookup(int fd)
{
    for (struct xddx_drm_file *f = xddx_current ? xddx_current->drm_files : NULL; f; f = f->next)
        if (f->fd == fd) return f;
    return NULL;
}
int xddx_drm_fd_valid(int fd) { return lookup(fd) != NULL; }
int drmOpen(const char *name, const char *busid)
{
    if (!xddx_drm_available()) return fail(38);
    struct xddx *p = xddx_current;
    struct xddx_drm_file *f = xddx_global_alloc(sizeof(*f), 1);
    if (!f) return fail(12);
    for (f->fd = 32; f->fd < 256 && lookup(f->fd); f->fd++) {}
    if (f->fd == 256) { xfree(f); return fail(24); }
    int e = ops()->open(p->sv->drm_ctx, name, busid, &f->file);
    if (e || !f->file) { xfree(f); return fail(e ? e : -5); }
    f->next = p->drm_files; p->drm_files = f;
    return f->fd;
}
int drmClose(int fd)
{
    struct xddx *p = xddx_current;
    struct xddx_drm_file *f = lookup(fd);
    if (!f) return fail(9);
    if (f->maps) return fail(16);
    int e = ops()->close(p->sv->drm_ctx, f->file);
    if (e) return fail(e);
    struct xddx_drm_file **link = &p->drm_files;
    while (*link != f) link = &(*link)->next;
    *link = f->next; xfree(f);
    return 0;
}
int drmIoctl(int fd, unsigned long command, void *arg)
{
    struct xddx_drm_file *f = lookup(fd);
    if (!f) return fail(9);
    uint32_t bytes = (command >> 16) & 0x3fffu;
    if (command != (uint32_t)command || bytes > 4096 || (bytes && !arg)) return fail(22);
    struct xddx *p = xddx_current;
    /* Preserve partial in/out arguments across restart, as ioctl(2) does.
     * Retry is time-bounded even when a provider reports EAGAIN forever. */
    uint64_t start = p->sv->now_us ? p->sv->now_us(p->sv->ctx) : 0;
    for (unsigned n = 0; n < 4096; n++) {
        int e = ops()->ioctl(p->sv->drm_ctx, f->file, command, arg, bytes);
        if (!e) return 0;
        if (e != -4 && e != -11) return fail(e);
        if (p->sv->now_us && p->sv->now_us(p->sv->ctx) - start >= XDDX_ENGINE_BUDGET_US) {
            if (!p->fault) p->fault = "xddx_drm_retry_timeout";
            return fail(110);
        }
    }
    if (!p->fault) p->fault = "xddx_drm_retry_timeout";
    return fail(110);
}
static int command(int fd, unsigned long index, void *data, unsigned long bytes, unsigned direction)
{
    if (index >= 0xc0 || bytes > 4096) return -22;
    return drmIoctl(fd, DRM_IOC(direction, DRM_IOCTL_BASE, DRM_COMMAND_BASE + index, bytes), data) ?
        -*xddx_errno_location() : 0;
}
int drmCommandNone(int fd, unsigned long index) { return command(fd, index, NULL, 0, 0); }
int drmCommandRead(int fd, unsigned long index, void *data, unsigned long bytes)
{ return command(fd, index, data, bytes, DRM_IOC_READ); }
int drmCommandWrite(int fd, unsigned long index, void *data, unsigned long bytes)
{ return command(fd, index, data, bytes, DRM_IOC_WRITE); }
int drmCommandWriteRead(int fd, unsigned long index, void *data, unsigned long bytes)
{ return command(fd, index, data, bytes, DRM_IOC_READ | DRM_IOC_WRITE); }
void *drmMalloc(int bytes) { return bytes > 0 ? xcalloc(1, bytes) : NULL; }
void drmFree(void *p) { xfree(p); }
void drmFreeVersion(drmVersionPtr v)
{ if (v) { xfree(v->name); xfree(v->date); xfree(v->desc); xfree(v); } }
drmVersionPtr drmGetLibVersion(int fd)
{
    (void)fd;
    drmVersionPtr v = xcalloc(1, sizeof(*v));
    if (v) { v->version_major = 2; v->version_minor = 4; v->version_patchlevel = 110; }
    return v;
}
drmVersionPtr drmGetVersion(int fd)
{
    drm_version_t v = {0};
    if (drmIoctl(fd, DRM_IOCTL_VERSION, &v) || v.name_len > 4096 || v.date_len > 4096 || v.desc_len > 4096)
        return NULL;
    drmVersionPtr r = xcalloc(1, sizeof(*r));
    if (!r) return NULL;
    r->name = v.name = xcalloc(v.name_len + 1, 1);
    r->date = v.date = xcalloc(v.date_len + 1, 1);
    r->desc = v.desc = xcalloc(v.desc_len + 1, 1);
    if (!r->name || !r->date || !r->desc || drmIoctl(fd, DRM_IOCTL_VERSION, &v)) { drmFreeVersion(r); return NULL; }
    r->version_major = v.version_major; r->version_minor = v.version_minor; r->version_patchlevel = v.version_patchlevel;
    r->name_len = v.name_len; r->date_len = v.date_len; r->desc_len = v.desc_len;
    return r;
}
char *drmGetDeviceNameFromFd(int fd) { return lookup(fd) ? xddx_strdup("/dev/dri/card0") : NULL; }
int drmSetMaster(int fd) { return drmIoctl(fd, DRM_IOCTL_SET_MASTER, NULL); }
int drmDropMaster(int fd) { return drmIoctl(fd, DRM_IOCTL_DROP_MASTER, NULL); }
int drmAuthMagic(int fd, drm_magic_t magic)
{ drm_auth_t a = {.magic = magic}; return drmIoctl(fd, DRM_IOCTL_AUTH_MAGIC, &a); }
int drmGetMagic(int fd, drm_magic_t *magic)
{ drm_auth_t a = {0}; int e = drmIoctl(fd, DRM_IOCTL_GET_MAGIC, &a); if (!e && magic) *magic = a.magic; return e; }
int drmGetCap(int fd, uint64_t capability, uint64_t *value)
{
    struct drm_get_cap cap = {.capability = capability};
    if (!value) return fail(22);
    int e = drmIoctl(fd, DRM_IOCTL_GET_CAP, &cap); if (!e) *value = cap.value; return e;
}
int drmCloseBufferHandle(int fd, uint32_t handle)
{ struct drm_gem_close c = {.handle = handle}; return drmIoctl(fd, DRM_IOCTL_GEM_CLOSE, &c); }
int drmPrimeFDToHandle(int fd, int prime, uint32_t *handle)
{
    struct drm_prime_handle p = {.fd = prime};
    int e = drmIoctl(fd, DRM_IOCTL_PRIME_FD_TO_HANDLE, &p); if (!e && handle) *handle = p.handle; return e;
}
int drmPrimeHandleToFD(int fd, uint32_t handle, uint32_t flags, int *prime)
{
    struct drm_prime_handle p = {.handle = handle, .flags = flags};
    int e = drmIoctl(fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &p); if (!e && prime) *prime = p.fd; return e;
}
int drmWaitVBlank(int fd, drmVBlankPtr v) { return drmIoctl(fd, DRM_IOCTL_WAIT_VBLANK, v); }
int drmCheckModesettingSupported(const char *busid)
{
    int fd = drmOpen(NULL, busid);
    if (fd < 0) return -*xddx_errno_location();
    struct drm_mode_card_res r = {0};
    int e = drmIoctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &r) ? -*xddx_errno_location() : 0;
    if (drmClose(fd) && !e) e = -*xddx_errno_location();
    return e;
}
Bool DRIOpenDRMMaster(ScrnInfoPtr scrn, unsigned long sarea, const char *busid, const char *name)
{
    (void)sarea;
    struct xddx_screen *s = xddx_screen(scrn);
    if (!s || s->drm_master_fd) return FALSE;
    int fd = drmOpen(name, busid);
    if (fd < 0) return FALSE;
    if (drmSetMaster(fd)) { drmClose(fd); return FALSE; }
    s->drm_master_fd = fd;
    return TRUE;
}
int DRIMasterFD(ScrnInfoPtr scrn)
{ struct xddx_screen *s = xddx_screen(scrn); return s && lookup(s->drm_master_fd) ? s->drm_master_fd : -1; }

void *xddx_mmap(void *address, size_t bytes, int protection, int flags, int fd, int64_t offset)
{
    struct xddx *p = xddx_current;
    struct xddx_drm_file *f = lookup(fd);
    if (!f || address || !bytes || bytes > (64u << 20) || offset < 0 || (offset & 4095) ||
        protection != 3 || flags != 1) { fail(22); return (void *)-1; }
    struct xddx_drm_map *m = xddx_global_alloc(sizeof(*m), 1);
    if (!m) { fail(12); return (void *)-1; }
    int e = ops()->map(p->sv->drm_ctx, f->file, offset, bytes, &m->address, &m->lease);
    if (e || !m->address || !m->lease) { xfree(m); fail(e ? e : -5); return (void *)-1; }
    m->file = f; m->bytes = bytes; m->next = p->drm_maps; p->drm_maps = m; f->maps++;
    return m->address;
}
int xddx_munmap(void *address, size_t bytes)
{
    struct xddx *p = xddx_current;
    struct xddx_drm_map **link = p ? &p->drm_maps : NULL;
    while (link && *link && ((*link)->address != address || (*link)->bytes != bytes)) link = &(*link)->next;
    if (!link || !*link) return fail(22);
    struct xddx_drm_map *m = *link;
    int e = ops()->unmap(p->sv->drm_ctx, m->lease);
    if (e) return fail(e);
    *link = m->next; m->file->maps--; xfree(m); return 0;
}
long xddx_drm_read(int fd, void *buffer, size_t bytes)
{
    struct xddx_drm_file *f = lookup(fd);
    if (!f || !buffer || !bytes || bytes > 65536) return fail(22);
    long n = ops()->read(xddx_current->sv->drm_ctx, f->file, buffer, bytes);
    if ((n < 0 && n != -11 && n != -4) || (n >= 0 && (size_t)n > bytes))
        if (!xddx_current->fault) xddx_current->fault = "xddx_drm_event_read_failed";
    return n < 0 ? fail(n) : (size_t)n > bytes ? fail(5) : n;
}
static int bad_event(void)
{
    if (xddx_current && !xddx_current->fault) xddx_current->fault = "xddx_drm_malformed_event";
    return fail(5);
}
int drmHandleEvent(int fd, drmEventContextPtr context)
{
    if (!context || context->version < 1 || context->version > DRM_EVENT_CONTEXT_VERSION) return fail(22);
    unsigned char buffer[1024];
    long got = xddx_drm_read(fd, buffer, sizeof(buffer));
    if (got < 0) return *xddx_errno_location() == 11 ? 0 : -1;
    for (size_t at = 0; at < (size_t)got;) {
        struct drm_event event;
        if ((size_t)got - at < sizeof(event)) return bad_event();
        memcpy(&event, buffer + at, sizeof(event));
        if (event.length < sizeof(event) || event.length > (size_t)got - at) return bad_event();
        if (event.type == DRM_EVENT_VBLANK || event.type == DRM_EVENT_FLIP_COMPLETE) {
            struct drm_event_vblank v;
            if (event.length < sizeof(v)) return bad_event();
            memcpy(&v, buffer + at, sizeof(v));
            if (event.type == DRM_EVENT_VBLANK && context->vblank_handler)
                context->vblank_handler(fd, v.sequence, v.tv_sec, v.tv_usec, (void *)(uintptr_t)v.user_data);
            if (event.type == DRM_EVENT_FLIP_COMPLETE && context->version >= 2 && context->page_flip_handler)
                context->page_flip_handler(fd, v.sequence, v.tv_sec, v.tv_usec, (void *)(uintptr_t)v.user_data);
        }
        at += event.length;
    }
    return 0;
}
int xddx_drm_fini(struct xddx *p)
{
    if (p != xddx_current) return -22;
    while (p->drm_maps) {
        struct xddx_drm_map *m = p->drm_maps;
        if (xddx_munmap(m->address, m->bytes)) return -*xddx_errno_location();
    }
    while (p->drm_files) if (drmClose(p->drm_files->fd)) return -*xddx_errno_location();
    return 0;
}

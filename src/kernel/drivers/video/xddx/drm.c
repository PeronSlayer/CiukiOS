/* libdrm file personality over display-owner leases, based on xf86drm.c
 * 2.4.110. No process descriptors or second hardware owner.
 * fx-gpumerge round 6: the server's one libdrm core for every DDX port
 * (nouveau over its provider's file operations, ATI over RADEON.CKM's
 * primary-file transport, both as struct xddx_drm_ops). Where the two
 * former copies differed, the libdrm 2.4.110 xf86drm.c/xf86drmMode.c form
 * is kept (drmGetLibVersion 1.3.0, drmGetMagic/drmAuthMagic -errno,
 * drmIsMaster by AUTH_MAGIC 0, drmSetInterfaceVersion, drmHandleEvent
 * versions 1-4 and its -1/EAGAIN without an event).
 * SPDX-License-Identifier: MIT */
#include "xddx_dri.h"
#include "xddx_drm.h"
#include "xddx_objects.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <poll.h>

struct xddx_drm_file {
    struct xddx_drm_file *next;
    void *file;
    int fd;
    unsigned maps;
    unsigned closed;    /* fx-intelops round 4: close(2)d, released at its last unmap */
};
struct xddx_drm_map {
    struct xddx_drm_map *next;
    struct xddx_drm_file *file;
    void *address, *lease;
    size_t bytes;
    unsigned scoped;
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
        if (f->fd == fd && !f->closed) return f;
    return NULL;
}
int xddx_drm_fd_valid(int fd) { return lookup(fd) != NULL; }
/* The provider's file behind a libdrm descriptor (a port's own transport
 * calls on the same file: ATI's front lease, its event readiness). */
void *xddx_drm_file_of(int fd) { struct xddx_drm_file *f = lookup(fd); return f ? f->file : NULL; }
int xddx_drm_ready(int fd)
{
    struct xddx_drm_file *f = lookup(fd);
    if (!f) return -9;
    return ops()->ready ? ops()->ready(xddx_current->sv->drm_ctx, f->file) : 1;
}
/* poll(2) over the server's libdrm descriptors (fx-intelops round 3:
 * xf86-video-intel 2.21.15 uxa/intel_display.c has_pending_events, a
 * zero-timeout readiness query). A DRM file is readable when its provider
 * reports a queued event (Linux drm_poll: EPOLLIN | EPOLLRDNORM while
 * event_list is non-empty); an unknown descriptor is POLLNVAL, as Linux
 * do_pollfd for a closed fd. The server sleeps only at its block-handler
 * boundary, so a caller's wait (timeout_ms != 0) is EINVAL, not a sleep. */
int xddx_poll(struct pollfd *fds, nfds_t count, int timeout_ms)
{
    if (!fds || !count || count > 256 || timeout_ms != 0) return fail(22);
    int ready = 0;
    for (nfds_t i = 0; i < count; i++) {
        fds[i].revents = 0;
        if (fds[i].fd < 0) continue;
        int r = xddx_drm_ready(fds[i].fd);
        if (r == -9) fds[i].revents = POLLNVAL;
        else if (r < 0) fds[i].revents = POLLERR;
        else if (r > 0) fds[i].revents = (short)(fds[i].events & POLLIN);
        if (fds[i].revents) ready++;
    }
    return ready;
}
int drmOpen(const char *name, const char *busid)
{
    if (!xddx_drm_available()) return fail(38);
    struct xddx *p = xddx_current;
    struct xddx_drm_file *f = xddx_global_alloc(sizeof(*f), 1);
    if (!f) return fail(12);
    for (f->fd = 32; f->fd < 256 && lookup(f->fd); f->fd++) {}
    if (f->fd == 256) { xfree(f); return fail(24); }
    int e = ops()->open(p->sv->drm_ctx, name, busid, &f->file);
    if (!f->file) { xfree(f); return fail(e ? e : -5); }
    f->next = p->drm_files; p->drm_files = f;
    /* A provider can finish open before its console publication fails.
     * Keep that cleanup token for fini; it is not a usable returned fd. */
    return e ? fail(e) : f->fd;
}
/* The provider's release of a file and its record. */
/* fx-intelops round 5: libdrm 2.4.110 keys a descriptor's context-tag
 * entry by the device it names (drmGetKeyFromFd: fstat's st_rdev). Every
 * descriptor of this server names its one DRM device, character major 226
 * minor 0 (Linux drm_core_init/drm_minor_alloc: /dev/dri/card0). */
unsigned long xddx_drm_key(int fd)
{
    return lookup(fd) ? (226ul << 8) : 0ul;
}
/* libdrm 2.4.110 drmClose 1688-1700: the context-tag entry of the device
 * the descriptor names goes with it (it is keyed by the device, so every
 * descriptor of the device shares it, as upstream). fx-vialand (review r1
 * finding 4): only the descriptor that created the entry (entry->fd, set
 * by drmGetEntry 643-661) drops it. Upstream another libdrm user, such as
 * the XvMC client (openchrome 0.6.0 viaXvMC.c 414 drmOpen, 229 drmClose),
 * is a separate process with its own table; here VIA's XvMC client runs in
 * the server's libdrm (via_xvmc_client_impl.h CX_drmOpen/CX_drmClose), and
 * its close must not destroy the X server's tags (DRICloseScreen's
 * drmGetContextTag). */
static void drop_tag_entry(int fd)
{
    void *table = xddx_current ? xddx_current->drm_hash_table : NULL, *value;
    unsigned long key = xddx_drm_key(fd);
    if (!table || drmHashLookup(table, key, &value)) return;
    drmHashEntry *entry = value;
    if (entry->fd != fd) return;   /* another libdrm user's descriptor (VIA in-kernel XvMC) */
    if (entry->tagTable) drmHashDestroy(entry->tagTable);
    drmHashDelete(table, key);
    drmFree(entry);
}
/* libdrm 2.4.110 drmAvailable 925-946: whether DRM minor 0 opens and
 * answers DRM_IOCTL_VERSION. The server's provider is its DRM device: it
 * is available when the provider is bound with its file operations (the
 * open/close/ioctl/map/read set a libdrm descriptor needs). */
int drmAvailable(void)
{
    return xddx_drm_available();
}
static int release_file(struct xddx_drm_file *f)
{
    struct xddx *p = xddx_current;
    int e = ops()->close(p->sv->drm_ctx, f->file);
    if (e) return e;
    struct xddx_drm_file **link = &p->drm_files;
    while (*link != f) link = &(*link)->next;
    *link = f->next; xfree(f);
    return 0;
}
/* close(2): the descriptor is gone at once; a file a mapping still holds
 * is released when its last mapping goes, as a vma holds vm_file on Linux
 * (mm/mmap.c remove_vma's fput, fs/file_table.c __fput). fx-intelops
 * round 4: xf86-video-intel 2.21.15 I830FreeScreen closes the master fd
 * before intel_bufmgr_fini unmaps its BOs (intel_driver.c 1095-1097). */
int drmClose(int fd)
{
    struct xddx_drm_file *f = lookup(fd);
    if (!f) return fail(9);
    drop_tag_entry(fd);
    if (f->maps) { f->closed = 1; return 0; }
    int e = release_file(f);
    return e ? fail(e) : 0;
}
int drmIoctl(int fd, unsigned long command, void *arg)
{
    struct xddx_drm_file *f = lookup(fd);
    if (!f) return fail(9);
    uint32_t bytes = (command >> 16) & 0x3fffu;
    if (command != (uint32_t)command || bytes > 4096 || (bytes && !arg)) return fail(22);
    struct xddx *p = xddx_current;
    struct xddx_drm_map *mapping = NULL;
    if (ops()->ioctl_mapped) {
        mapping = xddx_global_alloc(sizeof(*mapping), 1);
        if (!mapping) return fail(12);
    }
    /* Preserve partial in/out arguments across restart, as ioctl(2) does.
     * Retry is time-bounded even when a provider reports EAGAIN forever. */
    uint64_t start = p->sv->now_us ? p->sv->now_us(p->sv->ctx) : 0;
    for (unsigned n = 0; n < 4096; n++) {
        struct xddx_drm_ioctl_map alias = {0};
        int e = mapping ? ops()->ioctl_mapped(p->sv->drm_ctx, f->file, command, arg, bytes, &alias) :
                          ops()->ioctl(p->sv->drm_ctx, f->file, command, arg, bytes);
        if (alias.lease) {
            /* A successful map owns an alias even if a later ioctl step
             * fails. Never retry that ioctl or lose its cleanup record. */
            mapping->file = f; mapping->address = alias.address;
            mapping->lease = alias.lease; mapping->bytes = alias.bytes;
            mapping->next = p->drm_maps; p->drm_maps = mapping; f->maps++;
            if (!alias.address || !alias.bytes) return fail(e ? e : -5);
            return e ? fail(e) : 0;
        }
        if (!e) { xfree(mapping); return 0; }
        /* ioctl(2), and libdrm 2.4.110 drmIoctl over it, return a
         * driver's nonnegative result unchanged (Linux i810_drv's
         * DRM_I810_GETAGE/FSTATUS answer a positive value, drm_ioctl
         * 853-858 passes it through). */
        if (e > 0) { xfree(mapping); return e; }
        /* fx-chromerec Part 6: native LOCK already slept through its provider
         * budget. Ordinary contention must neither multiply that budget nor
         * poison the GPU. fx-recland: the lent master's provider (VIA); the
         * X server's own DRI1 masters (i810) keep the retry bound below. */
        if (command==DRM_IOCTL_LOCK && p->sv->dri1_authorize && (e==-11 || e==-16 || e==-4)) {
            xfree(mapping); return fail(e);
        }
        if (e != -4 && e != -11) { xfree(mapping); return fail(e); }
        if (p->sv->now_us && p->sv->now_us(p->sv->ctx) - start >= XDDX_ENGINE_BUDGET_US) {
            if (!p->fault) p->fault = "xddx_drm_retry_timeout";
            xfree(mapping); return fail(110);
        }
    }
    if (!p->fault) p->fault = "xddx_drm_retry_timeout";
    xfree(mapping); return fail(110);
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
/* xf86drm.c 1361-1380: the interface version ("MUST NOT GO ABOVE VERSION
 * 1.X"), not the package version. */
drmVersionPtr drmGetLibVersion(int fd)
{
    (void)fd;
    drmVersionPtr v = xcalloc(1, sizeof(*v));
    if (v) { v->version_major = 1; v->version_minor = 3; v->version_patchlevel = 0; }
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
/* xf86drm.c 1480-1502 */
int drmAuthMagic(int fd, drm_magic_t magic)
{
    drm_auth_t a = {.magic = magic};
    return drmIoctl(fd, DRM_IOCTL_AUTH_MAGIC, &a) ? -*xddx_errno_location() : 0;
}
int drmGetMagic(int fd, drm_magic_t *magic)
{
    drm_auth_t a = {0};
    if (!magic) return -22;
    *magic = 0;
    if (drmIoctl(fd, DRM_IOCTL_GET_MAGIC, &a)) return -*xddx_errno_location();
    *magic = a.magic;
    return 0;
}
/* xf86drm.c 3201-3217: a master answers AUTH_MAGIC 0 with EINVAL, any
 * other file with EACCES (the ioctl is DRM_MASTER). */
int drmIsMaster(int fd) { return drmAuthMagic(fd, 0) != -13; }
/* xf86drm.c 2990-3011 */
int drmSetInterfaceVersion(int fd, drmSetVersion *version)
{
    if (!version) return -22;
    drm_set_version_t sv = {.drm_di_major = version->drm_di_major, .drm_di_minor = version->drm_di_minor,
                            .drm_dd_major = version->drm_dd_major, .drm_dd_minor = version->drm_dd_minor};
    int r = drmIoctl(fd, DRM_IOCTL_SET_VERSION, &sv) ? -*xddx_errno_location() : 0;
    version->drm_di_major = sv.drm_di_major; version->drm_di_minor = sv.drm_di_minor;
    version->drm_dd_major = sv.drm_dd_major; version->drm_dd_minor = sv.drm_dd_minor;
    return r;
}
/* xf86drm.c 1435-1451 (fx-chromeh6 part 3: xf86-video-modesetting 0.9.0
 * driver.c probe_hw_pci compares it with the bound function's bus id).
 * Two GET_UNIQUE calls: the length, then the string; drmFreeBusid's
 * drmFree or the caller's free (both the server heap) releases it.
 * Bounded where upstream is not: at most 4095 bytes, and a length that
 * changed between the calls (Linux drm_getunique then copies nothing and
 * reports the new length, upstream's terminator would land outside the
 * buffer) answers NULL. */
char *drmGetBusid(int fd)
{
    drm_unique_t u = {0};
    if (drmIoctl(fd, DRM_IOCTL_GET_UNIQUE, &u) || u.unique_len > 4095) return NULL;
    size_t len = u.unique_len;
    u.unique = drmMalloc((int)len + 1);
    if (!u.unique) return NULL;
    if (drmIoctl(fd, DRM_IOCTL_GET_UNIQUE, &u) || u.unique_len != len) { drmFree(u.unique); return NULL; }
    u.unique[len] = '\0';
    return u.unique;
}
void drmFreeBusid(const char *busid) { drmFree((void *)busid); }
/* xf86drm.c drmMsg: the server's log instead of stderr. */
void drmMsg(const char *format, ...)
{
    if (!xddx_current || !xddx_current->sv->log || !format) return;
    va_list args;
    va_start(args, format);
    xddx_current->sv->log(xddx_current->sv->ctx, format, args);
    va_end(args);
}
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
    if (!handle) return fail(22);
    struct drm_prime_handle p = {.fd = prime};
    int e = drmIoctl(fd, DRM_IOCTL_PRIME_FD_TO_HANDLE, &p); if (!e && handle) *handle = p.handle; return e;
}
int drmPrimeHandleToFD(int fd, uint32_t handle, uint32_t flags, int *prime)
{
    if (!prime) return fail(22);
    struct drm_prime_handle p = {.handle = handle, .flags = flags};
    int e = drmIoctl(fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &p); if (!e && prime) *prime = p.fd; return e;
}
int drmWaitVBlank(int fd, drmVBlankPtr v) { return drmIoctl(fd, DRM_IOCTL_WAIT_VBLANK, v); }
/* Complete libdrm 2.4.110 xf86drmMode.c:318-321 wrapper. A legacy provider
 * refuses this real ioctl; a successful missing-KMS callback is never used. */
int drmModeRmFB(int fd, uint32_t bufferId)
{
    int ret=drmIoctl(fd,DRM_IOCTL_MODE_RMFB,&bufferId);
    return ret<0 ? -*xddx_errno_location() : ret;
}
int drmCheckModesettingSupported(const char *busid)
{
    int fd = drmOpen(NULL, busid);
    if (fd < 0) return -*xddx_errno_location();
    struct drm_mode_card_res r = {0};
    int e = drmIoctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &r) ? -*xddx_errno_location() : 0;
    if (drmClose(fd) && !e) e = -*xddx_errno_location();
    return e;
}
/* The KMS DDX's master: what xorg-server 1.7.7 dri.c DRIOpenDRMMaster does
 * (drmOpen by name and bus id, then the interface version that makes the
 * file the device's master) without its lock SAREA. That SAREA is a
 * DRM_IOCTL_ADD_MAP of _DRM_SHM/_DRM_CONTAINS_LOCK, which Linux 6.1 serves
 * only with CONFIG_DRM_LEGACY and a DRIVER_LEGACY or
 * DRIVER_KMS_LEGACY_CONTEXT driver (drm_ioctl.c DRM_LEGACY_IOCTL_DEF,
 * nouveau_drm.c CONFIG_NOUVEAU_LEGACY_CTX_SUPPORT); the linuxdrm layer
 * builds neither (linuxdrm/device.c). DRIOpenDRMMaster itself is the whole
 * 1.7.7 one (gen/dri.c.inc, the DRI1 screens); xf86-video-nouveau 1.0.1,
 * the one KMS DDX calling it, is routed here (its ciuki/native_driver.c). */
Bool xddx_kms_open_master(ScrnInfoPtr scrn, unsigned long sarea, const char *busid, const char *name)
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
int xddx_kms_master_fd(ScrnInfoPtr scrn)
{ struct xddx_screen *s = xddx_screen(scrn); return s && lookup(s->drm_master_fd) ? s->drm_master_fd : -1; }

static struct xddx_drm_map *map(int fd, int64_t offset, size_t bytes)
{
    struct xddx *p = xddx_current;
    struct xddx_drm_file *f = lookup(fd);
    if (!f || !bytes || bytes > (64u << 20) || offset < 0 || (offset & 4095)) { fail(22); return NULL; }
    struct xddx_drm_map *m = xddx_global_alloc(sizeof(*m), 1);
    if (!m) { fail(12); return NULL; }
    int e = ops()->map(p->sv->drm_ctx, f->file, offset, bytes, &m->address, &m->lease);
    if (!m->lease) { xfree(m); fail(e ? e : -5); return NULL; }
    m->file = f; m->bytes = bytes; m->next = p->drm_maps; p->drm_maps = m; f->maps++;
    if (e || !m->address) { fail(e ? e : -5); return NULL; }
    return m;
}
static int unmap(struct xddx_drm_map **link)
{
    struct xddx *p = xddx_current;
    struct xddx_drm_map *m = *link;
    int e = ops()->unmap(p->sv->drm_ctx, m->lease);
    if (e) return fail(e);
    struct xddx_drm_file *f = m->file;
    *link = m->next; f->maps--; xfree(m);
    /* A closed file's last mapping: its release (a refused one is retried
     * by xddx_drm_fini; the munmap itself succeeded). */
    if (f->closed && !f->maps) (void)release_file(f);
    return 0;
}
void *xddx_mmap(void *address, size_t bytes, int protection, int flags, int fd, int64_t offset)
{
    if (address || protection != 3 || flags != 1) { fail(22); return (void *)-1; }
    struct xddx_drm_map *m = map(fd, offset, bytes);
    return m ? m->address : (void *)-1;
}
int xddx_munmap(void *address, size_t bytes)
{
    struct xddx *p = xddx_current;
    struct xddx_drm_map **link = p ? &p->drm_maps : NULL;
    while (link && *link && ((*link)->scoped || (*link)->address != address || (*link)->bytes != bytes)) link = &(*link)->next;
    if (!link || !*link) return fail(22);
    return unmap(link);
}
/* A BO library's view (libdrm_radeon bo_map/bo_unmap): the mmap of the
 * offset GEM_MMAP returned, released by its own record. Kernel views of one
 * object opened under two handles share an address; munmap by address
 * could release the other view (and its file's reference). */
void *xddx_drm_map_view(int fd, int64_t offset, size_t bytes, void **view)
{
    if (!view) { fail(22); return (void *)-1; }
    struct xddx_drm_map *m = map(fd, offset, bytes);
    if (m) m->scoped = 1;
    *view = m;
    return m ? m->address : (void *)-1;
}
int xddx_drm_unmap_view(void *view, void *address, size_t bytes)
{
    struct xddx *p = xddx_current;
    struct xddx_drm_map **link = p && view ? &p->drm_maps : NULL;
    while (link && *link && *link != view) link = &(*link)->next;
    if (!link || !*link || !(*link)->scoped || (*link)->address != address || (*link)->bytes != bytes) return fail(22);
    return unmap(link);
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
/* xf86drmMode.c 999-1065 (drmHandleEvent), over the provider's bounded
 * nonblocking read: no event is read's -1/EAGAIN, as upstream; a record the
 * read cannot hold whole is the provider's fault (upstream trusts the
 * kernel's complete-event guarantee). */
int drmHandleEvent(int fd, drmEventContextPtr context)
{
    if (!context) return fail(22);
    unsigned char buffer[1024];
    long got = xddx_drm_read(fd, buffer, sizeof(buffer));
    if (got == 0) return 0;
    if (got < 0) return -1;
    if ((size_t)got < sizeof(struct drm_event)) return bad_event();
    for (size_t at = 0; at < (size_t)got;) {
        struct drm_event event;
        if ((size_t)got - at < sizeof(event)) return bad_event();
        memcpy(&event, buffer + at, sizeof(event));
        if (event.length < sizeof(event) || event.length > (size_t)got - at) return bad_event();
        if (event.type == DRM_EVENT_VBLANK || event.type == DRM_EVENT_FLIP_COMPLETE) {
            struct drm_event_vblank v;
            if (event.length < sizeof(v)) return bad_event();
            memcpy(&v, buffer + at, sizeof(v));
            void *data = (void *)(uintptr_t)v.user_data;
            if (event.type == DRM_EVENT_VBLANK) {
                if (context->version >= 1 && context->vblank_handler)
                    context->vblank_handler(fd, v.sequence, v.tv_sec, v.tv_usec, data);
            } else if (context->version >= 3 && context->page_flip_handler2)
                context->page_flip_handler2(fd, v.sequence, v.tv_sec, v.tv_usec, v.crtc_id, data);
            else if (context->version >= 2 && context->page_flip_handler)
                context->page_flip_handler(fd, v.sequence, v.tv_sec, v.tv_usec, data);
        } else if (event.type == DRM_EVENT_CRTC_SEQUENCE) {
            struct drm_event_crtc_sequence q;
            if (event.length < sizeof(q)) return bad_event();
            memcpy(&q, buffer + at, sizeof(q));
            if (context->version >= 4 && context->sequence_handler)
                context->sequence_handler(fd, q.sequence, q.time_ns, q.user_data);
        }
        at += event.length;
    }
    return 0;
}
int xddx_drm_fini(struct xddx *p)
{
    if (p != xddx_current) return -22;
    /* Release each identity directly, including BO views which plain
     * munmap must never select by their possibly shared address. */
    while (p->drm_maps) if (unmap(&p->drm_maps)) return -*xddx_errno_location();
    while (p->drm_files) {
        int e = release_file(p->drm_files);
        if (e) return e < 0 ? e : -e;
    }
    /* fx-intelops round 5: libdrm's per-process table (drmHashTable) of
     * this server: every device entry and its tag table, then the table. */
    if (p->drm_hash_table) {
        unsigned long key;
        void *value;
        while (drmHashFirst(p->drm_hash_table, &key, &value) == 1) {   /* 1: an entry */
            drmHashEntry *entry = value;
            if (entry->tagTable) drmHashDestroy(entry->tagTable);
            drmHashDelete(p->drm_hash_table, key);
            drmFree(entry);
        }
        drmHashDestroy(p->drm_hash_table);
        p->drm_hash_table = NULL;
    }
    p->drm_server_info = NULL;
    p->dri_module_loaded = false;
    return 0;
}

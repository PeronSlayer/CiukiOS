/* libdrm transport of the modesetting DDX on the Chrome9 module's device
 * (fx-chromeh6 part 3, decision D2), after the nouveau provider
 * (nv2d/ddx/drm_linux.c). Xorg opens /dev/dri/card0 once per probe and
 * once in PreInit (driver.c probe_hw_pci, PreInit drmOpen); each open here
 * is a primary file of the module through the layer's kernel-DDX entry
 * (linuxdrm_open_display: one current master on a KMS PROVIDER device),
 * the first primary file becoming master as drm_open does. The layer
 * admits one display file at a time, as Xorg's probe file is closed
 * before PreInit opens its own (driver.c probe_hw_pci close).
 *
 * The dumb objects the DDX creates are mapped as the release maps them
 * (drmmode_display.c dumb_bo_map: MODE_MAP_DUMB, then mmap of the fake
 * offset): the offset is resolved to the file's handle and the object's
 * kernel view (linuxdrm_bo_vmap, drm_gem_shmem_vmap: pages pinned for the
 * view's life). Chrome9 scans a framebuffer out through snooped GART PTEs
 * (chrome9_engine.c chrome9_sf_map_scanout: chrome9_collect_sgt_ptes with
 * snoop true), so CPU stores through this cached view are coherent with
 * IGA1's fetch, as Xorg's cached mmap of the same shmem object is on Linux
 * (drm_gem_shmem_mmap without map_wc). SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xddx_dri.h"
#include "xddx_objects.h"
#include "drm_chrome9.h"
#include "linuxdrm.h"
#include "chrome9_port.h"
#include <drm.h>
#include <drm_mode.h>
#include <string.h>
struct object {
    struct object *next;
    uint32_t handle;
    uint64_t offset, bytes;
};
struct native_file {
    struct linuxdrm_file *file;
    struct object *objects;
    unsigned maps;
};
struct native_mapping {
    struct native_mapping *next;
    struct native_file *file;
    struct linuxdrm_bo_view view;
    Bool mapped, broken;
};
static void release_failed(void)
{
    if (xddx_current && !xddx_current->fault)
        xddx_current->fault = "chrome9_ddx_mapping_release";
}
static int mapping_release(struct chrome9_ddx_drm *d, struct native_mapping *m)
{
    if (m->broken) return -5;
    int e = 0;
    if (m->mapped) {
        e = linuxdrm_bo_vunmap_checked(m->file->file, &m->view);
        if (!e) { m->mapped = FALSE; d->views--; }
    }
    if (e) { m->broken = TRUE; release_failed(); }
    return e;
}
/* The layer copies ioctl arguments through these, as it copies a Linux
 * process's: here the DDX's own (kernel) records. */
static int read_memory(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes)
{
    (void)ctx;
    if (!address || address > UINTPTR_MAX || bytes > UINTPTR_MAX - (uintptr_t)address) return -14;
    memcpy(dst, (const void *)(uintptr_t)address, bytes); return 0;
}
static int write_memory(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes)
{
    (void)ctx;
    if (!address || address > UINTPTR_MAX || bytes > UINTPTR_MAX - (uintptr_t)address) return -14;
    memcpy((void *)(uintptr_t)address, src, bytes); return 0;
}
static const struct linuxdrm_user memory = {.read = read_memory, .write = write_memory};
/* libdrm 2.4.110 xf86drm.c drmMatchBusID (lines 677-718): exact match
 * (strcasecmp), else both ids read as "pci:%04x:%02x:%02x.%u" or, failing
 * that, "PCI:%u:%u:%u" (domain 0), domains ignored when the interface 1.4
 * was refused. The two sscanf formats are read here as sscanf reads them:
 * leading blanks before each conversion, %0Nx at most N hex digits. */
static int scan_number(const char **text, unsigned base, unsigned width, unsigned *out)
{
    const char *s = *text;
    while (*s == ' ' || *s == '\t' || *s == '\n') s++;
    unsigned v = 0, n = 0;
    for (; !width || n < width; n++, s++) {
        unsigned d = *s >= '0' && *s <= '9' ? (unsigned)(*s - '0') :
                     base == 16 && *s >= 'a' && *s <= 'f' ? (unsigned)(*s - 'a' + 10) :
                     base == 16 && *s >= 'A' && *s <= 'F' ? (unsigned)(*s - 'A' + 10) : base;
        if (d >= base) break;
        v = v * base + d;
    }
    if (!n) return 0;
    *text = s; *out = v; return 1;
}
static int scan_busid(const char *id, unsigned v[4])
{
    const char *s = id;
    if (!strncmp(s, "pci:", 4) && (s += 4, scan_number(&s, 16, 4, &v[0])) && *s++ == ':' &&
        scan_number(&s, 16, 2, &v[1]) && *s++ == ':' && scan_number(&s, 16, 2, &v[2]) && *s++ == '.' &&
        scan_number(&s, 10, 0, &v[3]))
        return 1;
    s = id; v[0] = 0;
    return !strncmp(s, "PCI:", 4) && (s += 4, scan_number(&s, 10, 0, &v[1])) && *s++ == ':' &&
           scan_number(&s, 10, 0, &v[2]) && *s++ == ':' && scan_number(&s, 10, 0, &v[3]);
}
static int match_busid(const char *id1, const char *id2, int pci_domain_ok)
{
    if (!strcasecmp(id1, id2)) return 1;
    if (strncasecmp(id1, "pci", 3)) return 0;
    unsigned a[4], b[4];
    if (!scan_busid(id1, a) || !scan_busid(id2, b)) return 0;
    if (!pci_domain_ok) a[0] = b[0] = 0;
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3];
}
/* libdrm drmOpenByBusid (xf86drm.c): interface 1.4 first (PCI domains),
 * 1.1 when refused, then the kernel's bus id (drmGetBusid: GET_UNIQUE for
 * the length, then the string) compared with drmMatchBusID; a file whose id
 * does not match is closed. Linux answers drm_pci_set_busid's
 * "pci:0000:00:01.0" for the module's PCI function (the layer's
 * drm_set_busid, fx-chromeh6 part 3). */
static int busid_matches(struct linuxdrm_file *file, const char *busid)
{
    int pci_domain_ok = 1;
    struct drm_set_version sv = {1, 4, -1, -1};
    if (linuxdrm_ioctl(file, DRM_IOCTL_SET_VERSION, &sv, sizeof(sv), (uintptr_t)&sv, &memory)) {
        pci_domain_ok = 0;
        sv = (struct drm_set_version){1, 1, -1, -1};
        (void)linuxdrm_ioctl(file, DRM_IOCTL_SET_VERSION, &sv, sizeof(sv), (uintptr_t)&sv, &memory);
    }
    struct drm_unique u = {0};
    int e = linuxdrm_ioctl(file, DRM_IOCTL_GET_UNIQUE, &u, sizeof(u), (uintptr_t)&u, &memory);
    if (e) return e;
    if (!u.unique_len || u.unique_len > 4095) return -19;
    size_t len = u.unique_len;
    char *buf = xddx_global_alloc(len + 1, 1);
    if (!buf) return -12;
    u.unique = buf;
    e = linuxdrm_ioctl(file, DRM_IOCTL_GET_UNIQUE, &u, sizeof(u), (uintptr_t)&u, &memory);
    if (!e && u.unique_len != len) e = -19;
    if (!e) { buf[len] = 0; e = match_busid(buf, busid, pci_domain_ok) ? 0 : -19; }
    xfree(buf);
    return e;
}
static int open_file(void *ctx, const char *name, const char *busid, void **out)
{
    struct chrome9_ddx_drm *d = ctx;
    *out = NULL;
    if (!d || !d->port || (name && strcmp(name, "chrome9"))) return -19;
    struct linuxdrm_device *device = chrome9_port_device(d->port);
    if (!device) return -19;
    struct native_file *f = xddx_global_alloc(sizeof(*f), 1);
    if (!f) return -12;
    int e = linuxdrm_open_display(device, 0, &f->file);
    if (e) { xfree(f); return e; }
    if (busid && (e = busid_matches(f->file, busid))) {
        int c = linuxdrm_close(f->file);
        if (c) {
            /* An open file the layer refused to release stays the
             * provider's display file; drmOpen reports the failure. */
            d->display = f; d->files++;
            return c;
        }
        xfree(f);
        return e;
    }
    d->display = f; d->files++; *out = f; return 0;
}
static int close_file(void *ctx, void *file)
{
    struct chrome9_ddx_drm *d = ctx;
    struct native_file *f = file;
    if (!d || !f || f != d->display) return -22;
    if (f->maps) return -16;
    /* drm_release: the master's framebuffers are removed (drm_fb_release,
     * the CRTC disabled through the module's pipe_disable), its objects
     * closed, then mastership ends. */
    int e = linuxdrm_close(f->file);
    if (e) return e;
    while (f->objects) { struct object *o = f->objects; f->objects = o->next; xfree(o); }
    d->display = NULL; d->files--; xfree(f); return 0;
}
static struct object *find(struct native_file *f, uint32_t handle)
{
    struct object *o = f->objects;
    while (o && o->handle != handle) o = o->next;
    return o;
}
static int ioctl_file(void *ctx, void *file, uint32_t cmd, void *arg, uint32_t bytes)
{
    (void)ctx;
    struct native_file *f = file;
    Bool created = cmd == DRM_IOCTL_MODE_CREATE_DUMB, mapped = cmd == DRM_IOCTL_MODE_MAP_DUMB;
    struct object *fresh = created ? xddx_global_alloc(sizeof(*fresh), 1) : NULL;
    if (created && !fresh) return -12;
    int e = linuxdrm_ioctl(f->file, cmd, arg, bytes, bytes ? (uintptr_t)arg : 0, &memory);
    if (!e && fresh) {
        const struct drm_mode_create_dumb *c = arg;
        fresh->handle = c->handle; fresh->bytes = c->size; fresh->offset = 0;
        fresh->next = f->objects; f->objects = fresh; fresh = NULL;
    }
    xfree(fresh);
    if (!e && mapped) {
        const struct drm_mode_map_dumb *m = arg;
        struct object *o = find(f, m->handle);
        if (o) o->offset = m->offset;
    }
    if (!e && (cmd == DRM_IOCTL_MODE_DESTROY_DUMB || cmd == DRM_IOCTL_GEM_CLOSE)) {
        uint32_t handle = cmd == DRM_IOCTL_GEM_CLOSE ? ((const struct drm_gem_close *)arg)->handle :
                          ((const struct drm_mode_destroy_dumb *)arg)->handle;
        struct object **link = &f->objects;
        while (*link && (*link)->handle != handle) link = &(*link)->next;
        if (*link) { struct object *o = *link; *link = o->next; xfree(o); }
    }
    /* A quarantined device (a BUG or a hung wait inside the module) or a
     * revoked lease: keep it visible at the native boundary, as the void
     * upstream callbacks may ignore it, and retain every backing. */
    if ((e == -5 || e == -110) && xddx_current && !xddx_current->fault)
        xddx_current->fault = "chrome9_ddx_drm_failure";
    return e;
}
static int map_file(void *ctx, void *file, uint64_t offset, size_t bytes, void **address, void **lease)
{
    struct chrome9_ddx_drm *d = ctx;
    struct native_file *f = file;
    *address = NULL; *lease = NULL;
    struct object *o;
    for (o = f->objects; o && (!o->offset || o->offset != offset); o = o->next) {}
    if (!o || !bytes || bytes > o->bytes) return -22;
    struct native_mapping *m = xddx_global_alloc(sizeof(*m), 1);
    if (!m) return -12;
    m->file = f;
    int e = linuxdrm_bo_vmap(f->file, o->handle, &m->view);
    if (!e) { m->mapped = TRUE; d->views++; }
    if (!e && (!m->view.pixels || bytes > m->view.bytes || m->view.iomem)) e = -5;
    if (e) {
        if (e == -5 || e == -110) release_failed();
        if (mapping_release(d, m)) {
            /* mmap never returned this lease to the common ledger: keep it
             * under the provider, and its file open. */
            m->next = d->retained_mappings; d->retained_mappings = m;
            f->maps++; d->mappings++;
        } else xfree(m);
        return e;
    }
    f->maps++; d->mappings++;
    *address = (void *)m->view.pixels; *lease = m; return 0;
}
static int unmap_file(void *ctx, void *lease)
{
    struct chrome9_ddx_drm *d = ctx;
    struct native_mapping *m = lease;
    if (!d || !m) return -22;
    int e = mapping_release(d, m);
    if (e) return e;
    m->file->maps--; d->mappings--; xfree(m); return 0;
}
static long read_file(void *ctx, void *file, void *buffer, size_t bytes)
{
    (void)ctx;
    struct native_file *f = file;
    return bytes > 65536 ? -22 : linuxdrm_read(f->file, (uintptr_t)buffer, bytes, &memory);
}
const struct xddx_drm_ops chrome9_ddx_drm_ops = {
    .open = open_file, .close = close_file, .ioctl = ioctl_file,
    .map = map_file, .unmap = unmap_file, .read = read_file
};

/* Trusted in-kernel libdrm transport on the existing nouveau device.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xddx_dri.h"
#include "xddx_objects.h"
#include "drm_linux.h"
#include "../nouveau61/nv61.h"
#include "../../linuxdrm/linuxdrm.h"
#include <nouveau_drm.h>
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
    unsigned references;
};
struct native_mapping {
    struct native_mapping *next;
    struct native_file *file;
    struct linuxdrm_bo_view view;
    void *pin;
    Bool mapped, broken;
};
static void release_failed(void)
{
    if (xddx_current && !xddx_current->fault)
        xddx_current->fault = "nouveau_ddx_mapping_release";
}
static int mapping_release(struct nouveau_ddx_drm *d, struct native_mapping *m)
{
    if (m->broken) return -5;
    int e = 0;
    if (m->mapped) {
        e = linuxdrm_bo_vunmap_checked(m->file->file, &m->view);
        if (!e) { m->mapped = FALSE; d->views--; }
    }
    if (!e && m->pin) {
        e = nv61_cpu_release_checked(d->device, m->pin);
        if (!e) m->pin = NULL;
    }
    if (e) { m->broken = TRUE; release_failed(); }
    return e;
}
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
static int open_file(void *ctx, const char *name, const char *busid, void **out)
{
    struct nouveau_ddx_drm *d = ctx;
    *out = NULL;
    if (!d || !d->device || (name && strcmp(name, "nouveau"))) return -19;
    struct pci_device pci = {.domain = d->pci.domain, .bus = d->pci.bus, .dev = d->pci.dev, .func = d->pci.func};
    char *expected = DRICreatePCIBusID(&pci);
    if (!expected) return -12;
    int match = !busid || !strcmp(busid, expected); xfree(expected);
    if (!match) return -19;
    if (d->master) {
        struct native_file *f = d->master;
        f->references++; d->files++; *out = f; return 0;
    }
    struct native_file *f = xddx_global_alloc(sizeof(*f), 1);
    if (!f) return -12;
    int e = linuxdrm_open_display(nv61_device(d->device), 0, &f->file);
    if (e) { xfree(f); return e; }
    f->references = 1; d->master = f;
    d->files++; *out = f; return 0;
}
static int close_file(void *ctx, void *file)
{
    struct nouveau_ddx_drm *d = ctx;
    struct native_file *f = file;
    if (!d || !f || !f->references) return -22;
    if (f->references > 1) { f->references--; d->files--; return 0; }
    if (f->maps) return -16;
    int e = linuxdrm_close(f->file);
    if (e) return e;
    while (f->objects) { struct object *o = f->objects; f->objects = o->next; xfree(o); }
    d->master = NULL; d->files--; xfree(f); return 0;
}
static int ioctl_file(void *ctx, void *file, uint32_t cmd, void *arg, uint32_t bytes)
{
    (void)ctx;
    struct native_file *f = file;
    uint32_t nr = cmd & 0xff;
    Bool new_object = nr == DRM_COMMAND_BASE + DRM_NOUVEAU_GEM_NEW;
    Bool object_info = nr == DRM_COMMAND_BASE + DRM_NOUVEAU_GEM_INFO;
    struct object *fresh = new_object || object_info ? xddx_global_alloc(sizeof(*fresh), 1) : NULL;
    if ((new_object || object_info) && !fresh) return -12;
    int e = linuxdrm_ioctl(f->file, cmd, arg, bytes, bytes ? (uintptr_t)arg : 0, &memory);
    if (!e && fresh) {
        const struct drm_nouveau_gem_info *info = new_object ? &((struct drm_nouveau_gem_new *)arg)->info : arg;
        struct object *o;
        for (o = f->objects; o && o->handle != info->handle; o = o->next) {}
        if (!o) { o = fresh; fresh = NULL; o->next = f->objects; f->objects = o; }
        o->handle = info->handle; o->offset = info->map_handle; o->bytes = info->size;
    }
    xfree(fresh);
    if (!e && cmd == DRM_IOCTL_GEM_CLOSE) {
        uint32_t handle = ((const struct drm_gem_close *)arg)->handle;
        struct object **link = &f->objects;
        while (*link && (*link)->handle != handle) link = &(*link)->next;
        if (*link) { struct object *o = *link; *link = o->next; xfree(o); }
    }
    /* Fatal engine errors may be ignored by void upstream callbacks. Keep
     * them visible at the native request boundary and retain all backing. */
    if ((e == -5 || e == -110 ||
         ((nr == DRM_COMMAND_BASE + DRM_NOUVEAU_GEM_PUSHBUF || cmd == DRM_IOCTL_MODE_CURSOR) && e && e != -4 && e != -11)) &&
        xddx_current && !xddx_current->fault)
        xddx_current->fault = "nouveau_ddx_drm_failure";
    return e;
}
static int map_file(void *ctx, void *file, uint64_t offset, size_t bytes, void **address, void **lease)
{
    struct nouveau_ddx_drm *d = ctx;
    struct native_file *f = file;
    *address = NULL; *lease = NULL;
    struct object *o;
    for (o = f->objects; o && o->offset != offset; o = o->next) {}
    if (!o || !bytes || bytes > o->bytes) return -22;
    struct native_mapping *m = xddx_global_alloc(sizeof(*m), 1);
    if (!m) return -12;
    m->file = f;
    /* Pin before vmap: TTM cannot move a persistent libdrm CPU pointer.
     * cpu_reach also applies the pre-NV50 placement rule below BAR1. */
    int e = nv61_cpu_reach(d->device, f->file, o->handle, &m->pin);
    if (!e) e = linuxdrm_bo_vmap(f->file, o->handle, &m->view);
    if (!e) { m->mapped = TRUE; d->views++; }
    if (!e && (!m->view.pixels || bytes > m->view.bytes)) e = -5;
    if (e) {
        if (e == -5 || e == -110) release_failed();
        if (mapping_release(d, m)) {
            /* mmap never returned this lease to the common ledger. Keep
             * it under the provider instead, and keep its file open. */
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
    struct nouveau_ddx_drm *d = ctx;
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
const struct xddx_drm_ops nouveau_ddx_drm_ops = {
    .open = open_file, .close = close_file, .ioctl = ioctl_file,
    .map = map_file, .unmap = unmap_file, .read = read_file
};

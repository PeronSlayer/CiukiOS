/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: linuxdrm_ciuki_driver, the one V/drm/drm.h driver of
 * every whole Linux module (adapter.h has the wire). A normal kernel file:
 * it includes CiukiOS headers only and reaches the Linux side through the
 * linuxdrm.h seam. */
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "../drm/drm.h"
#include "../render3d.h"
#include "adapter.h"

static const struct linuxdrm_ciuki_owner *registered;

int linuxdrm_ciuki_register(const struct linuxdrm_ciuki_owner *o)
{
    if (!o || !o->service || !o->layout) return -EINVAL;
    if (registered && registered != o) return -EBUSY;
    registered = o;
    return 0;
}

void linuxdrm_ciuki_unregister(const struct linuxdrm_ciuki_owner *o)
{
    if (registered == o) registered = NULL;
}

struct ldrm_client {
    const struct linuxdrm_ciuki_owner *owner;
    struct render3d_service *service;
    struct linuxdrm_file *file;
    struct ciuki_drm_info lease;        /* the owner's layout of this OPEN (present_bo) */
};

/* ---- round 4: client mappings (doc 13.1) ---------------------------------
 * One record per MAP. It is linked in `maps` while its client is open
 * (linked) and referenced by the owner while the owner's user mapping
 * exists (owned); it is freed when neither holds it. Every function below
 * runs under the service reservation (the wire, or the owner's fault and
 * release paths), so the list needs no other lock. */
struct linuxdrm_ciuki_map {
    struct linuxdrm_ciuki_map *next;
    struct ldrm_client *client;          /* NULL once the client closed */
    struct render3d_service *service;    /* whose host allocator holds the record */
    struct linuxdrm_mapping *mapping;    /* the layer's vma; NULL after linuxdrm_unmap */
    const void *space;
    uint64_t offset;                     /* fake offset of page 0 (bytes) */
    uint32_t pages, address, prot;
    uint32_t *frames;
    void *cookie;
    bool linked, owned;
};
static struct linuxdrm_ciuki_map *maps;
static struct linuxdrm_ciuki_map_stats map_stats;

void linuxdrm_ciuki_map_stats(struct linuxdrm_ciuki_map_stats *out) { *out = map_stats; }

uint32_t linuxdrm_ciuki_map_frame(const struct linuxdrm_ciuki_map *m, uint32_t index)
{
    return m && m->frames && index < m->pages ? m->frames[index] : 0;
}

static uint32_t frame_value(const struct linuxdrm_map_page *p)
{
    return ((uint32_t)p->frame & ~0xFFFu) | ((uint32_t)p->caching & LINUXDRM_CIUKI_FRAME_CACHING) |
           LINUXDRM_CIUKI_FRAME_VALID;
}

static void map_free(struct linuxdrm_ciuki_map *m)
{
    struct render3d_service *s = m->service;
    if (m->frames) s->host.free(s->host.ctx, m->frames);
    s->host.free(s->host.ctx, m);
    map_stats.live--;
}

static void map_unlink(struct linuxdrm_ciuki_map *m)
{
    for (struct linuxdrm_ciuki_map **at = &maps; *at; at = &(*at)->next)
        if (*at == m) { *at = m->next; break; }
    m->next = NULL;
    m->linked = false;
}

/* The client side ends (UNMAP, the client's close): the layer's vma closes
 * (the object reference of the mapping), the frames are forgotten. */
static int map_detach(struct linuxdrm_ciuki_map *m)
{
    int e = m->mapping ? linuxdrm_unmap(m->mapping) : 0;
    if (e) return e;
    m->mapping = NULL;
    if (m->frames) for (uint32_t i = 0; i < m->pages; i++) m->frames[i] = 0;
    map_unlink(m);
    return 0;
}

void linuxdrm_ciuki_map_released(struct linuxdrm_ciuki_map *m)
{
    if (!m || !m->owned) return;
    m->owned = false;
    m->cookie = NULL;
    if (m->linked && map_detach(m)) return;   /* an unwound close keeps it linked: the client close retries */
    if (!m->linked) map_free(m);
}

void linuxdrm_ciuki_revoke(const void *space, uint64_t offset, uint64_t bytes)
{
    if (!bytes) return;
    uint64_t end = offset + bytes < offset ? UINT64_MAX : offset + bytes;
    for (struct linuxdrm_ciuki_map *m = maps; m; m = m->next) {
        uint64_t mend = m->offset + ((uint64_t)m->pages << 12);
        if (m->space != space || end <= m->offset || offset >= mend) continue;
        uint64_t a = offset > m->offset ? offset : m->offset, b = end < mend ? end : mend;
        uint32_t first = (uint32_t)((a - m->offset) >> 12), last = (uint32_t)((b - m->offset + 4095) >> 12);
        for (uint32_t i = first; i < last; i++) m->frames[i] = 0;
        map_stats.revokes++;
        map_stats.revoked_pages += last - first;
        if (m->owned && m->client && m->client->owner->revoke_client)
            m->client->owner->revoke_client(m->client->owner->ctx, m->cookie, first, last - first);
    }
}

int linuxdrm_ciuki_fault(struct linuxdrm_ciuki_map *m, uint32_t index, uint32_t *frame)
{
    *frame = 0;
    if (!m || !m->linked || !m->client || !m->mapping || index >= m->pages || registered != m->client->owner)
        return -EFAULT;
    if (!m->frames[index]) {
        struct linuxdrm_map_page pg;
        int e = linuxdrm_map_pages(m->mapping, index, 1, &pg);
        if (e) { map_stats.refused++; return e == -EOPNOTSUPP ? -EFAULT : e; }
        m->frames[index] = frame_value(&pg);
    }
    map_stats.faults++;
    *frame = m->frames[index];
    return 0;
}

#define MAP_CHUNK 16u
static int ld_map(struct ldrm_client *c, struct ciuki_drm_map *r)
{
    const struct linuxdrm_ciuki_owner *o = c->owner;
    struct render3d_service *s = c->service;
    if (r->pad || (r->prot != PROT_READ && r->prot != (PROT_READ | PROT_WRITE))) return r->prot & PROT_EXEC ? -EACCES : -EINVAL;
    if (!o->map_client) return -EOPNOTSUPP;
    struct linuxdrm_mapping *mapping;
    const void *space;
    int e = linuxdrm_map(c->file, r->offset, r->bytes, (r->prot & PROT_WRITE) != 0, &mapping, &space);
    if (e) return e;
    uint32_t pages = linuxdrm_map_size(mapping);
    struct linuxdrm_ciuki_map *m = s->host.alloc(s->host.ctx, sizeof(*m));
    uint32_t *frames = s->host.alloc(s->host.ctx, (size_t)pages * sizeof(uint32_t));
    if (!m || !frames) {
        if (m) s->host.free(s->host.ctx, m);
        if (frames) s->host.free(s->host.ctx, frames);
        (void)linuxdrm_unmap(mapping);
        return -ENOMEM;
    }
    memset(m, 0, sizeof(*m));
    m->client = c; m->service = s; m->mapping = mapping; m->space = space; m->offset = r->offset;
    m->pages = pages; m->prot = r->prot; m->frames = frames;
    map_stats.live++;
    /* Every page now, as MAP_POPULATE: the module's fault handler decides
     * the frames; a VRAM object is refused before anything is mapped. */
    for (uint32_t i = 0; i < pages && !e; i += MAP_CHUNK) {
        struct linuxdrm_map_page pg[MAP_CHUNK];
        uint32_t n = pages - i < MAP_CHUNK ? pages - i : MAP_CHUNK;
        e = linuxdrm_map_pages(mapping, i, n, pg);
        for (uint32_t k = 0; !e && k < n; k++) frames[i + k] = frame_value(&pg[k]);
    }
    if (e) map_stats.refused++;
    if (!e) {
        m->linked = true; m->next = maps; maps = m;
        void *cookie = NULL;
        uint32_t address = 0;
        m->owned = true;
        e = o->map_client(o->ctx, m, pages, r->prot, &address, &cookie);
        if (e) m->owned = false;
        else { m->cookie = cookie; m->address = address; r->address = address; map_stats.maps++; }
        if (e) map_unlink(m);
    }
    if (e) {
        (void)linuxdrm_unmap(mapping);
        m->mapping = NULL;
        map_free(m);
    }
    return e;
}

static int ld_unmap(struct ldrm_client *c, const struct ciuki_drm_unmap *r)
{
    const struct linuxdrm_ciuki_owner *o = c->owner;
    uint64_t bytes = (r->bytes + 4095u) & ~(uint64_t)4095u;
    for (struct linuxdrm_ciuki_map *m = maps; m; m = m->next) {
        if (m->client != c || m->address != r->address || ((uint64_t)m->pages << 12) != bytes || !r->bytes) continue;
        if (!m->owned || !o->unmap_client) return -EINVAL;
        int e = o->unmap_client(o->ctx, m->cookie);   /* map_released runs inside it */
        if (!e) map_stats.unmaps++;
        return e;
    }
    return -EINVAL;
}

/* PRESENT (round 5: the one record of fx-svga round 4 and fx-gpuplat round
 * 4, doc 14.1): the record's shape is checked here, the owner shows it on
 * the client's lease; without the owner's hook, Linux drm_ioctl's answer
 * to a foreign ioctl type. */
static int ld_present_bo(struct ldrm_client *c, const struct ciuki_drm_present *r)
{
    const struct linuxdrm_ciuki_owner *o = c->owner;
    if (!o->present_bo) return -ENOTTY;
    if ((r->cpp != 2 && r->cpp != 4) || !r->width || !r->height || r->width > 8192 || r->height > 8192 ||
        (uint64_t)r->pitch < (uint64_t)r->width * r->cpp) return -EINVAL;
    return o->present_bo(o->ctx, c->file, r, &c->lease);
}

int linuxdrm_ciuki_present_view(struct linuxdrm_file *f, const struct ciuki_drm_present *r,
                                struct linuxdrm_bo_view *view)
{
    if (!f || !r || !view || !r->width || !r->height || (r->cpp != 2 && r->cpp != 4)) return -EINVAL;
    int e = linuxdrm_bo_vmap(f, r->handle, view);
    if (e) return e;
    uint64_t last = (uint64_t)r->offset + (uint64_t)(r->height - 1) * r->pitch + (uint64_t)r->width * r->cpp;
    if (last > view->bytes) {
        linuxdrm_bo_vunmap(f, view);
        return -EINVAL;
    }
    return 0;
}

void linuxdrm_ciuki_present_view_end(struct linuxdrm_file *f, struct linuxdrm_bo_view *view)
{
    linuxdrm_bo_vunmap(f, view);
}

/* GTT_COPY (fx-i915 round 7, abi.h): the record's shape is checked here,
 * the owner copies with the caller's memory. */
static int ld_gtt_copy(struct ldrm_client *c, const struct ciuki_drm_gtt_copy *r, const struct linuxdrm_user *user)
{
    const struct linuxdrm_ciuki_owner *o = c->owner;
    if (!o->gtt_copy) return -ENOTTY;
    if (r->write > 1 || !r->bytes || r->bytes > CIUKI_DRM_GTT_COPY_MAX || r->offset > UINT64_MAX - r->bytes ||
        r->data > UINT64_MAX - r->bytes) return -EINVAL;
    return o->gtt_copy(o->ctx, c->file, r, user);
}

static int ld_private(struct ldrm_client *c, uint32_t request, void *argument, uint32_t bytes,
                      const struct linuxdrm_user *user)
{
    if (!argument && bytes) return -EINVAL;
    switch (request) {
    case CIUKI_DRM_IOCTL_GTT_COPY:
        return bytes == sizeof(struct ciuki_drm_gtt_copy) ? ld_gtt_copy(c, argument, user) : -EINVAL;
    case CIUKI_DRM_IOCTL_MAP:
        return bytes == sizeof(struct ciuki_drm_map) ? ld_map(c, argument) : -EINVAL;
    case CIUKI_DRM_IOCTL_UNMAP:
        return bytes == sizeof(struct ciuki_drm_unmap) ? ld_unmap(c, argument) : -EINVAL;
    case CIUKI_DRM_IOCTL_PRESENT:
        return bytes == sizeof(struct ciuki_drm_present) ? ld_present_bo(c, argument) : -EINVAL;
    default:
        return -ENOTTY;
    }
}

/* QUERY fills the layout and creates nothing; OPEN opens the Linux file.
 * drm_file.pid is 0: the framework names the client's pid only after the
 * open publishes it, and nothing in the layer grants authority by pid. */
static int ld_open(struct render3d_service *s, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *info,
                   void **priv)
{
    const struct linuxdrm_ciuki_owner *o = registered;
    *priv = NULL;
    if (!o || o->service != s) return -ENODEV;
    int e = o->layout(o->ctx, s, a, info);
    if (e || a->kind == CIUKI_DRM_QUERY) return e;
    /* The module is bound by the owner's reserve (adapter.h). */
    if (!o->device) return -ENODEV;
    struct ldrm_client *c = s->host.alloc(s->host.ctx, sizeof(*c));
    if (!c) return -ENOMEM;
    memset(c, 0, sizeof(*c));
    c->owner = o;
    c->service = s;
    c->lease = *info;
    e = linuxdrm_open(o->device, 0, 0, &c->file);
    if (e) { s->host.free(s->host.ctx, c); return e; }
    *priv = c;
    return 0;
}

/* drm_release; a failed (unwound) release keeps the client (drm.h).
 * Round 4: the client's mappings end first (a vma holds its file): their
 * pages are revoked in the owner's mapping (which stays until the process
 * unmaps it or exits; an access faults and is refused), the layer's vma
 * closes. */
static int ld_close(void *priv)
{
    struct ldrm_client *c = priv;
    for (struct linuxdrm_ciuki_map *m = maps, *next; m; m = next) {
        next = m->next;
        if (m->client != c) continue;
        if (m->owned && c->owner->revoke_client) c->owner->revoke_client(c->owner->ctx, m->cookie, 0, m->pages);
        int e = map_detach(m);
        if (e) return e;
        if (!m->owned) map_free(m);
        else {
            /* The owner still holds it: frames go with the client's
             * service; the record stays for map_released. */
            m->service->host.free(m->service->host.ctx, m->frames);
            m->frames = NULL;
            m->client = NULL;
        }
    }
    int e = linuxdrm_close(c->file);
    if (e) return e;
    c->service->host.free(c->service->host.ctx, c);
    return 0;
}

static int ld_control(void *priv, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    (void)priv; (void)a; (void)data; (void)bytes;
    return -EOPNOTSUPP;
}

/* The transport's drm_user_copy (32-bit CiukiOS user addresses) behind the
 * layer's 64-bit linuxdrm_user (N-S1): a CiukiOS address is zero-extended
 * on the way in, so one above 4 GiB cannot name the caller's memory. */
static int ld_user_read(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes)
{
    const struct drm_user_copy *u = ctx;
    if (address > UINT32_MAX) return -EFAULT;
    return u->read(u->ctx, dst, (uint32_t)address, bytes);
}

static int ld_user_write(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes)
{
    const struct drm_user_copy *u = ctx;
    if (address > UINT32_MAX) return -EFAULT;
    return u->write(u->ctx, (uint32_t)address, src, bytes);
}

static int ld_control_ref(void *priv, struct ciuki_w32_render3d_args *a, const struct drm_control_ref *r)
{
    struct ldrm_client *c = priv;
    if (r->record_bytes != sizeof(struct ciuki_drm_ioctl_ref) || a->format ||
        r->ioctl.data_address || r->ioctl.data_bytes) return -EINVAL;
    const struct linuxdrm_user user = { (void *)r->user, ld_user_read, ld_user_write };
    if (((a->resource >> 8) & 0xFFu) == CIUKI_DRM_IOCTL_TYPE)
        return ld_private(c, a->resource, r->argument, r->argument_bytes, &user);
    return linuxdrm_ioctl(c->file, a->resource, r->argument, r->argument_bytes, r->ioctl.argument_address, &user);
}

static uint32_t ld_control_out(uint32_t command, const void *record, uint32_t bytes)
{
    (void)record;
    /* The private requests never reach drm_ioctl, so the layer has no
     * reply for them: MAP is _IOWR (the address comes back, also after an
     * error, as drm_ioctl copies an _IOWR argument back); UNMAP, PRESENT
     * and GTT_COPY are _IOW (nothing). */
    if (((command >> 8) & 0xFFu) == CIUKI_DRM_IOCTL_TYPE)
        return command == CIUKI_DRM_IOCTL_MAP && bytes == sizeof(struct ciuki_drm_map) ? bytes : 0;
    return linuxdrm_ioctl_out(linuxdrm_bound(), command, bytes);
}

static int ld_transfer(void *priv, uint32_t format, uint32_t at, void *data, uint32_t bytes, bool write)
{
    (void)priv; (void)format; (void)at; (void)data; (void)bytes; (void)write;
    return -EOPNOTSUPP;
}

static int ld_present(void *priv, const struct fb_device *fb)
{
    struct ldrm_client *c = priv;
    return c->owner->present ? c->owner->present(c->owner->ctx, c->file, fb) : -EOPNOTSUPP;
}

static int ld_present_plane(void *priv, const struct fb_device *fb, uint32_t plane)
{
    struct ldrm_client *c = priv;
    return c->owner->present_plane ? c->owner->present_plane(c->owner->ctx, c->file, fb, plane) : -EOPNOTSUPP;
}

/* The display worker's poll while the lease is live: the layer's polled
 * progress; nonzero once the module was quarantined (drm_reap faults the
 * service). */
static int ld_poll(void *priv)
{
    struct ldrm_client *c = priv;
    return linuxdrm_poll(c->owner->device);
}

const struct drm_driver linuxdrm_ciuki_driver = {
    .id = 0,   /* the family travels in ciuki_drm_info.driver (the owner's layout); drm.c never reads id */
    .open = ld_open,
    .close = ld_close,
    .control = ld_control,
    .transfer = ld_transfer,
    .present = ld_present,
    .present_plane = ld_present_plane,
    .poll = ld_poll,
    .present_window = NULL,
    .control_ref = ld_control_ref,
    .control_out = ld_control_out,
};

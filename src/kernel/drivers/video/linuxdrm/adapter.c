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
    /* fx-gpuhist round 24: a window drawable's client (adapter.h
     * PRESENT_WINDOW): its last PRESENT record is the window's picture;
     * dirty once a module request other than GEM_CLOSE followed it (round
     * 25). Round 25 (lead decision 2): `frame` is the reference held on the
     * record's object (linuxdrm_bo_hold; NULL: nothing recorded), dropped
     * by the next record and by the client's close (frame_drop). */
    bool window, dirty;
    struct ciuki_drm_present front;
    struct drm_gem_object *frame;
    /* fx-r300 c24: the file is the primary node's, authenticated by the
     * owner's display server (ld_open's DRI2 path), so it may open the new
     * names a re-queried layout gives (drm_gem_open_ioctl is DRM_AUTH). */
    bool primary;
    /* fx-drmrender (ld_open_render): a render client's file, opened on the
     * render minor only; never the lease holder, so nothing it sends
     * presents (EACCES). */
    bool render;
};

/* uapi drm.h (v6.1.100): DRM_IOCTL_GEM_CLOSE = DRM_IOW(0x09, struct
 * drm_gem_close), 8 bytes (adapter.c includes no Linux header). */
#define LD_DRM_IOCTL_GEM_CLOSE 0x40086409u

/* Round 25: the window's picture released (the next record, the close). */
static void frame_drop(struct ldrm_client *c)
{
    struct drm_gem_object *obj = c->frame;
    c->frame = NULL;
    if (obj) linuxdrm_bo_put(c->file, obj);
}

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

/* ---- fx-kmod K2: the adapter's retained pointers ---------------------------
 * docs/design/kernel-modules.md KM10.7 (rule 2), KM10.7.1. Round 3 of the
 * contract let each module link this file privately ("Moves"); the K2
 * directive keeps the layer's CiukiOS side in the kernel once and exports it
 * to the family modules, so the adapter's slots are retained pointers into
 * a module and get the treatment of every other registration export
 * (CKM_EXPORT_RETAINS(linuxdrm, linuxdrm_ciuki_unregister) on
 * linuxdrm_ciuki_register), as Linux pairs drm_dev_register with
 * drm_dev_unregister before a driver module's text goes
 * (drivers/gpu/drm/drm_drv.c v6.12):
 *   registered            the owner record (the module's storage, with the
 *                         module's hooks);
 *   an open client        its `owner` (freed with the client by ld_close,
 *                         which the service's unbind runs);
 *   a client mapping      the owner's cookie and the object space while a
 *                         process still maps the object: such a mapping is
 *                         an application using the module's 3D, and the
 *                         unbind query refuses (linuxdrm_ciuki_maps_live).
 * The route records of kernel.c and irq_kernel.c have their own scanners and
 * clear (linuxdrm_kernel_references, linuxdrm_kernel_irq_references,
 * linuxdrm_kernel_unbind_clear), which the display class calls beside these
 * (drivers/fbdev.c display_ops_slots, display_slots_clear): this file stays
 * free of references to the kernel platform (tests/host/test_linuxdrm.py
 * links it with the layer library alone). */
static unsigned ld_in(const void *p, uint32_t lo, uint32_t hi)
{
    uint32_t a = (uint32_t)(uintptr_t)p;   /* kernel addresses are 32 bit (sync.h ksync_addr_in) */
    return p && a >= lo && a < hi;
}
/* The scanner of the unload scan: every slot above that points into
 * [lo, hi). Only addresses are compared; no record of a module is read. */
unsigned linuxdrm_references(uint32_t lo, uint32_t hi)
{
    unsigned n = ld_in(registered, lo, hi) + linuxdrm_layer_references(lo,hi);
    for (const struct linuxdrm_ciuki_map *m = maps; m; m = m->next)
        n += ld_in(m->cookie, lo, hi) + ld_in(m->space, lo, hi) + (m->client ? ld_in(m->client->owner, lo, hi) : 0);
    return n;
}
/* Client mappings a process still holds (the query's busy_3d). */
uint32_t linuxdrm_ciuki_maps_live(void) { return map_stats.live; }
/* KM10.4 step 5, the display binding's end. One display owner registers per
 * boot and the service that carried its clients has been closed and freed
 * (the owner's detach unregistered it): whatever is still recorded is a
 * leftover of the ended binding and is forgotten, so a later owner (the
 * module loaded again, at any address) can register. A record that cannot
 * be forgotten (a mapping a process holds) stays and stays counted. */
void linuxdrm_ciuki_unbind_clear(void) { registered = NULL; }


static uint32_t frame_value(const struct linuxdrm_map_page *p)
{
    return ((uint32_t)p->frame & ~0xFFFu) | ((uint32_t)p->caching & LINUXDRM_CIUKI_FRAME_CACHING) |
           LINUXDRM_CIUKI_FRAME_VALID;
}

static int map_frame(const struct linuxdrm_ciuki_map *m,uint32_t index,uint32_t *frame)
{
    *frame=0;
    if (!m || !m->linked || !m->client || !m->mapping || index>=m->pages || registered!=m->client->owner)
        return -EFAULT;
    /* Cached frames never bypass hold/quarantine or the module's fault
     * handler: firmware may have replaced the aperture's translations. */
    struct linuxdrm_map_page pg;
    int e=linuxdrm_map_pages(m->mapping,index,1,&pg);
    if (e) { map_stats.refused++; return e==-EOPNOTSUPP ? -EFAULT : e; }
    *frame=frame_value(&pg);
    return 0;
}

uint32_t linuxdrm_ciuki_map_frame(const struct linuxdrm_ciuki_map *m,uint32_t index)
{
    if (!m || !m->frames || index>=m->pages || !m->frames[index]) return 0;
    uint32_t frame;
    return map_frame(m,index,&frame) ? 0 : frame;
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
    int e=map_frame(m,index,frame);
    if (e) return e;
    m->frames[index]=*frame;
    map_stats.faults++;
    return 0;
}

#define MAP_CHUNK 16u
static int ld_map(struct ldrm_client *c, struct ciuki_drm_map *r)
{
    const struct linuxdrm_ciuki_owner *o = c->owner;
    struct render3d_service *s = c->service;
    if (r->pad || (r->prot != PROT_READ && r->prot != (PROT_READ | PROT_WRITE))) return r->prot & PROT_EXEC ? -EACCES : -EINVAL;
    if (!o->map_client) return -EOPNOTSUPP;
    /* Round 25: a mapping no longer refuses the window's repaint (adapter.h
     * PRESENT_WINDOW: the record holds its object; CPU writes are the
     * client's own rendering, as Linux's Present copies them). */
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
    if (!(c->window ? o->present_window_bo != NULL : o->present_bo != NULL)) return -ENOTTY;
    if ((r->cpp != 2 && r->cpp != 4) || !r->width || !r->height || r->width > 8192 || r->height > 8192 ||
        (uint64_t)r->pitch < (uint64_t)r->width * r->cpp) return -EINVAL;
    if (!c->window) return o->present_bo(o->ctx, c->file, r, &c->lease);
    /* fx-gpuhist round 24: a window drawable's client names its finished
     * frame (adapter.h PRESENT_WINDOW): inside the drawable's size, of the
     * OPEN's colour depth; PRESENT_WINDOW shows it. */
    if (r->width > c->lease.width || r->height > c->lease.height || r->cpp * 8u != c->lease.color_bits) return -EINVAL;
    /* Round 25 (lead decision 2): the object itself, looked up once and
     * held, as drm_gem_fb_init_with_funcs (drm_gem_framebuffer_helper.c
     * v6.1.100) holds a framebuffer's: -ENOENT for an unknown handle,
     * -EINVAL when the record's rows end beyond the object (its min_size
     * check); a refused record keeps the previous picture. */
    struct drm_gem_object *obj;
    int e = linuxdrm_bo_hold(c->file, r->handle, &obj);
    if (e) return e;
    uint64_t last = (uint64_t)r->offset + (uint64_t)(r->height - 1) * r->pitch + (uint64_t)r->width * r->cpp;
    if (last > linuxdrm_bo_size(obj)) {
        linuxdrm_bo_put(c->file, obj);
        return -EINVAL;
    }
    frame_drop(c);
    c->frame = obj;
    c->front = *r;
    c->dirty = false;
    return 0;
}

/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW of a window
 * drawable's client (drm.c drm_present_window; the boxes placed and clipped
 * to the screen by core/display_drawable.c): the recorded object copied into
 * the window's visible boxes by the owner (adapter.h). */
static int ld_present_window(void *priv, const struct fb_device *fb, uint32_t plane, const struct render3d_window *w)
{
    struct ldrm_client *c = priv;
    const struct linuxdrm_ciuki_owner *o = c->owner;
    if (c->render) return -EACCES;   /* fx-drmrender, as ld_present */
    if (!c->window || !o->present_window_bo) return -EOPNOTSUPP;
    if ((plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK) || !w || !c->frame) return -EINVAL;
    if (!fb || c->front.cpp * 8u != fb->bpp) return -EACCES;
    if (drm_window_boxes_check(w, fb, c->front.width, c->front.height)) return -EINVAL;
    if ((w->flags & R3D_WINDOW_REPAINT) && c->dirty) return -EAGAIN;
    uint32_t rect[R3D_WINDOW_BOXES][6];
    unsigned n = drm_window_rects(w, rect);
    /* fx-gpuhist round 26 (lead decision 2): the window's R5G6B5 frame on a 5:5:5 desktop (or the reverse) is
     * converted inside the owner's copy, never put on the screen as it is. */
    unsigned mode = drm_frame_conversion(fb, false);
    if (mode)
        return o->present_window_convert ?
            o->present_window_convert(o->ctx, c->file, c->frame, &c->front, &c->lease, fb, (const uint32_t (*)[6])rect, n,
                                      mode) : -EOPNOTSUPP;
    return o->present_window_bo(o->ctx, c->file, c->frame, &c->front, &c->lease, fb, (const uint32_t (*)[6])rect, n);
}

int linuxdrm_ciuki_present_view(struct linuxdrm_file *f, const struct ciuki_drm_present *r,
                                struct linuxdrm_bo_view *view)
{
    if (!f || !r || !view || !r->width || !r->height || (r->cpp != 2 && r->cpp != 4)) return -EINVAL;
    int e = linuxdrm_bo_vmap(f, r->handle, view);
    if (e) return e;
    uint64_t last = (uint64_t)r->offset + (uint64_t)(r->height - 1) * r->pitch + (uint64_t)r->width * r->cpp;
    if (last > view->bytes) {
        e = linuxdrm_bo_vunmap(f, view);
        return e ? e : -EINVAL;
    }
    return 0;
}

int linuxdrm_ciuki_present_view_end(struct linuxdrm_file *f, struct linuxdrm_bo_view *view)
{
    return linuxdrm_bo_vunmap(f, view);
}

/* fx-gpuhist round 26 (lead decision 2): adapter.h. The CPU view of the frame (the held object's, else the record's
 * handle's), then drm_convert_copy from the record's plane: the frame is read once, the screen is written once and
 * never read. Upstream: the X server composites into the screen from a pixmap whose CPU access first waited for the
 * engine (xorg-server exa/exa.c ExaDoPrepareAccess -> exaWaitSync); the wait is the owner's, before this call. */
int linuxdrm_ciuki_convert_frame(struct linuxdrm_file *f, struct drm_gem_object *frame,
                                 const struct ciuki_drm_present *r, const struct fb_device *fb,
                                 const uint32_t (*rect)[6], unsigned count, unsigned mode)
{
    if (!f || !r || !fb || !rect || !count || count > R3D_WINDOW_BOXES || r->cpp != 2 || !r->width || !r->height) return -EINVAL;
    /* each rectangle lies inside the record's plane (the destination is drm_convert_copy's check) */
    for (unsigned i = 0; i < count; i++)
        if (!rect[i][4] || !rect[i][5] || (uint64_t)rect[i][0] + rect[i][4] > r->width ||
            (uint64_t)rect[i][1] + rect[i][5] > r->height) return -EINVAL;
    struct linuxdrm_bo_view view;
    int e = frame ? linuxdrm_bo_vmap_object(f, frame, &view) : linuxdrm_bo_vmap(f, r->handle, &view);
    if (e) return e;
    uint64_t last = (uint64_t)r->offset + (uint64_t)(r->height - 1) * r->pitch + (uint64_t)r->width * r->cpp;
    e = last > view.bytes ? -EINVAL :
        drm_convert_copy(fb, (const volatile uint8_t *)view.pixels + r->offset, r->pitch, view.bytes - r->offset, rect,
                         count, mode);
    /* The release's own error (linuxdrm.h: a held or unwound device keeps
     * the view) is the answer when the copy succeeded. */
    int released = linuxdrm_bo_vunmap(f, &view);
    return e ? e : released;
}

static int ld_private(struct ldrm_client *c, uint32_t request, void *argument, uint32_t bytes)
{
    if (!argument && bytes) return -EINVAL;
    switch (request) {
    case CIUKI_DRM_IOCTL_MAP:
        return bytes == sizeof(struct ciuki_drm_map) ? ld_map(c, argument) : -EINVAL;
    case CIUKI_DRM_IOCTL_UNMAP:
        return bytes == sizeof(struct ciuki_drm_unmap) ? ld_unmap(c, argument) : -EINVAL;
    case CIUKI_DRM_IOCTL_PRESENT:
        /* fx-drmrender: the private present is the lease holder's, as a
         * KMS page flip or DRI2 swap is the master's: a render client gets
         * drm_ioctl_permit's answer for an ioctl without DRM_RENDER_ALLOW. */
        if (c->render) return -EACCES;
        return bytes == sizeof(struct ciuki_drm_present) ? ld_present_bo(c, argument) : -EINVAL;
    default:
        return -ENOTTY;
    }
}

static int open_client(const struct linuxdrm_ciuki_owner *o, struct render3d_service *s, struct ciuki_drm_info *info,
                       void **priv);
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
    /* fx-d3d89 round 3 (abi.h CIUKI_DRM_INFO_PRESENT_PLANE): PRESENT_PLANE
     * reaches only an owner that implements it (ld_present_plane), whatever
     * the owner's layout said. */
    if (!e) {
        info->flags &= ~CIUKI_DRM_INFO_PRESENT_PLANE;
        if (o->present_plane) info->flags |= CIUKI_DRM_INFO_PRESENT_PLANE;
    }
    if (e || a->kind == CIUKI_DRM_QUERY) return e;
    /* fx-radeonops review Low 3: the OPEN's layout took the lease holder's
     * buffers (the Radeon KMS owner's DRI2 back or window back); a refusal
     * from here on gives them back at once, through the same hook as the
     * holder's close (adapter.h client_closed). drm.c's rollback unreserve
     * would also release them, but fx-drmrender skips it while render
     * clients keep the device reserved. drm.c admits one lease holder at a
     * time, so no other client shares what the layout took, and this
     * client's info never reached its process (no name was opened). */
    e = open_client(o, s, info, priv);
    if (e && o->client_closed) o->client_closed(o->ctx);
    return e;
}

static int open_client(const struct linuxdrm_ciuki_owner *o, struct render3d_service *s, struct ciuki_drm_info *info,
                       void **priv)
{
    int e;
    /* fx-gpuhist round 24: a window drawable's client needs the owner's
     * window present (display_drawable's answer for a family without). */
    if (s->window_open && !o->present_window_bo) return -EOPNOTSUPP;
    /* The module is bound by the owner's reserve (adapter.h). */
    if (!o->device) return -ENODEV;
    struct ldrm_client *c = s->host.alloc(s->host.ctx, sizeof(*c));
    if (!c) return -ENOMEM;
    memset(c, 0, sizeof(*c));
    c->owner = o;
    c->service = s;
    c->lease = *info;
    c->window = s->window_open;
    /* Render clients are authenticated by the render node. linuxdrm_open
     * falls back to primary only for drivers without DRIVER_RENDER.
     * fx-r300 c21: a DRI2 client (the layout names a back buffer) gets a
     * primary file its display server authenticates (adapter.h). */
    int render = !(o->authenticate && info->back);
    e = linuxdrm_open(o->device, 0, render, &c->file);
    if (e) { s->host.free(s->host.ctx, c); return e; }
    if (!render && (e = o->authenticate(o->ctx, c->file))) {
        int closed = linuxdrm_close(c->file);
        if (closed) return closed;   /* an unwound release keeps the file (and c) */
        s->host.free(s->host.ctx, c);
        return e;
    }
    c->primary = !render;
    *priv = c;
    return 0;
}

/* fx-drmrender (drm.h open_render; abi.h CIUKI_DRM_RENDER_TOKEN): a render
 * client, the file a Linux process opens on /dev/dri/renderD128 (v6.1.100
 * drm_drv.c DRM_MINOR_RENDER; drm_file.c drm_open_helper: a render file
 * never becomes master, so drm_master_open is not called and it needs no
 * authentication). The owner lays the request out as for QUERY: no back,
 * front or scanout name is offered or granted (those belong to the lease
 * holder's OPEN), and drm.c clears them anyway. The file is the render
 * minor's or nothing (LINUXDRM_OPEN_RENDER_ONLY), so every ioctl reaches
 * upstream drm_ioctl, whose drm_ioctl_permit admits exactly the
 * DRM_RENDER_ALLOW entries of the core and family tables. The private
 * requests keep their meaning: MAP and UNMAP map the client's own objects
 * (a render node's mmap of a GEM offset), PRESENT is refused (ld_private). */
static int ld_open_render(struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                          struct ciuki_drm_info *info, void **priv)
{
    const struct linuxdrm_ciuki_owner *o = registered;
    *priv = NULL;
    if (!o || o->service != s) return -ENODEV;
    struct ciuki_w32_render3d_args q = *a;
    q.kind = CIUKI_DRM_QUERY;
    int e = o->layout(o->ctx, s, &q, info);
    if (e) return e;
    info->front = info->back = info->color_pitch = info->flags = 0;
    if (!o->device) return -ENODEV;   /* bound by the owner's reserve (adapter.h) */
    struct ldrm_client *c = s->host.alloc(s->host.ctx, sizeof(*c));
    if (!c) return -ENOMEM;
    memset(c, 0, sizeof(*c));
    c->owner = o;
    c->service = s;
    c->lease = *info;
    c->render = true;
    e = linuxdrm_open(o->device, 0, LINUXDRM_OPEN_RENDER_ONLY, &c->file);
    if (e) { s->host.free(s->host.ctx, c); return e; }
    *priv = c;
    return 0;
}

/* fx-r300 c24 (drm.h buffers; abi.h CIUKI_DRM_BUFFERS; design
 * f7-family-radeon-r300.md 21.42): the owner's layout asked again for the
 * open client, as a DRI2 client's DRI2GetBuffers after the server's
 * DRI2InvalidateBuffers. The owner sees the request kind (it acquires as
 * for OPEN) and the client's window-ness as at its OPEN (window_open set
 * around the call, as drm.c sets it around an OPEN; a client request runs
 * under drm_use, and no OPEN can run while this client exists). The new
 * layout replaces the lease; the window's recorded picture named an
 * invalidated buffer and is dropped. A layout naming a DRI2 back for a
 * render-node file (ld_open would have opened the primary node for it) is
 * refused: that file cannot open the name (the client reopens). */
static int ld_buffers(void *priv, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *info)
{
    struct ldrm_client *c = priv;
    const struct linuxdrm_ciuki_owner *o = c->owner;
    struct render3d_service *s = c->service;
    if (c->render) return -EACCES;   /* fx-drmrender: drm.c never sends it; no drawable */
    if (registered != o) return -ENODEV;
    bool was = s->window_open;
    s->window_open = c->window;
    int e = o->layout(o->ctx, s, a, info);
    s->window_open = was;
    if (e) return e;
    if (info->back && o->authenticate && !c->primary) return -EACCES;   /* ld_open's rule for a back */
    c->lease = *info;
    frame_drop(c);
    c->dirty = false;
    return 0;
}

/* drm_release; a failed (unwound) release keeps the client (drm.h).
 * Round 4: the client's mappings end first (a vma holds its file): their
 * pages are revoked in the owner's mapping (which stays until the process
 * unmaps it or exits; an access faults and is refused), the layer's vma
 * closes. Round 25: the window's picture is dropped right before the
 * file's release (exactly once: frame_drop forgets it first). */
static int ld_close(void *priv)
{
    struct ldrm_client *c = priv;
    if (linuxdrm_device_held(c->owner->device)) return -EBUSY;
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
    frame_drop(c);
    int e = linuxdrm_close(c->file);
    if (e) return e;
    /* fx-radeonops final round: the lease holder's buffers go back now
     * (adapter.h client_closed). Every client of this adapter holds the
     * lease; with fx-drmrender's render clients the call is the lease
     * holder's alone (!c->render). */
    if (!c->render && c->owner->client_closed) c->owner->client_closed(c->owner->ctx);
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
    if (((a->resource >> 8) & 0xFFu) == CIUKI_DRM_IOCTL_TYPE)
        return ld_private(c, a->resource, r->argument, r->argument_bytes);
    /* Round 24: a module request may draw into the recorded object; round
     * 25: GEM_CLOSE only drops a handle, the record holds the object. */
    if (a->resource != LD_DRM_IOCTL_GEM_CLOSE) c->dirty = true;
    const struct linuxdrm_user user = { (void *)r->user, ld_user_read, ld_user_write };
    return linuxdrm_ioctl(c->file, a->resource, r->argument, r->argument_bytes, r->ioctl.argument_address, &user);
}

static uint32_t ld_control_out(uint32_t command, const void *record, uint32_t bytes)
{
    (void)record;
    /* The private requests never reach drm_ioctl, so the layer has no
     * reply for them: MAP is _IOWR (the address comes back, also after an
     * error, as drm_ioctl copies an _IOWR argument back); UNMAP and
     * PRESENT are _IOW (nothing). */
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
    if (c->render) return -EACCES;   /* fx-drmrender: the lease holder's (drm.c never sends it) */
    return c->owner->present ? c->owner->present(c->owner->ctx, c->file, fb) : -EOPNOTSUPP;
}

static int ld_present_plane(void *priv, const struct fb_device *fb, uint32_t plane)
{
    struct ldrm_client *c = priv;
    if (c->render) return -EACCES;   /* fx-drmrender, as ld_present */
    return c->owner->present_plane ? c->owner->present_plane(c->owner->ctx, c->file, fb, plane) : -EOPNOTSUPP;
}

/* The display worker's poll while the lease is live: the layer's polled
 * progress; nonzero once the module was quarantined (drm_reap faults the
 * service). */
static int ld_poll(void *priv)
{
    struct ldrm_client *c = priv;
    /* fx-r300 round 7: the owner's own maintenance first (adapter.h poll). */
    int e = c->owner->poll ? c->owner->poll(c->owner->ctx) : 0;
    int q = linuxdrm_poll(c->owner->device);
    return q ? q : e;
}

/* fx-gpunv A9: DRM_IOCTL_WAIT_VBLANK (drm.h wait_vblank: Linux v6.1.100
 * drm_wait_vblank_ioctl, DRM_UNLOCKED) for the lease holder's WGL client,
 * in the calling thread after the transport released its reservation. The
 * layer is serialized by the service reservation (w32_render3d_locked, as
 * the mapping fault path); each check takes it for one ioctl and the wait
 * sleeps outside it (the service host's yield, one tick), so the display
 * worker and other requests keep running, as upstream's wait holds no
 * lock. A not-yet-reached target comes back as upstream's -EINTR restart
 * (linuxdrm_wait_vblank: LINUXDRM_VBLANK_PENDING) and is asked again;
 * DRM_WAIT_ON's 3 s bound then asks once more for upstream's -EBUSY with
 * the reply. Every other answer is the module's: no vblank support
 * (-EOPNOTSUPP), a render file (drm_ioctl_permit -EACCES), the type checks
 * (-EINVAL), or the layer's transient refusal (a device held across Stand
 * by: -EAGAIN at once, fx-gpunv review r1 finding 4). Without the
 * reservation service (host harnesses) there is no wait (-EOPNOTSUPP). */
#pragma weak w32_render3d_locked
struct ld_vblank { struct ldrm_client *c; struct linuxdrm_vblank v; int restart; };
static int ld_vblank_locked(void *arg)
{
    struct ld_vblank *k = arg;
    return linuxdrm_wait_vblank(k->c->file, &k->v, k->restart);
}
static int ld_wait_vblank(void *priv, struct ciuki_drm_wait_vblank *w)
{
    struct ldrm_client *c = priv;
    const struct render3d_host *h = &c->service->host;
    if (!w32_render3d_locked || !h->now_us || !h->yield) return -EOPNOTSUPP;
    struct ld_vblank k = {c, {w->type, w->sequence, 0, 0}, 1};
    uint64_t end = h->now_us(h->ctx) + 3000000u;
    for (;;) {
        k.restart = h->now_us(h->ctx) >= end ? 2 : 1;
        int e = w32_render3d_locked(ld_vblank_locked, &k);
        if (e == LINUXDRM_VBLANK_PENDING && k.restart == 1) { h->yield(h->ctx); continue; }
        if (e == LINUXDRM_VBLANK_PENDING) e = -EBUSY;   /* never at restart 2: DRM_WAIT_ON's expiry */
        if (e == -EAGAIN) return e;                      /* transient: nothing to copy back */
        *w = (struct ciuki_drm_wait_vblank){k.v.type, k.v.sequence, k.v.tval_sec, k.v.tval_usec};
        return e;
    }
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
    .present_window = ld_present_window,   /* fx-gpuhist round 24 */
    .control_ref = ld_control_ref,
    .control_out = ld_control_out,
    .buffers = ld_buffers,   /* fx-r300 c24 */
    .open_render = ld_open_render,   /* fx-drmrender */
    .wait_vblank = ld_wait_vblank,   /* fx-gpunv A9 */
};

/* Native front retention on real KMS framebuffer/BO objects.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "include/ciuki_radeon_kms_ldrm.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare" /* upstream TTM resource header */
#include "radeon.h"
#include "radeon_object.h"
#pragma clang diagnostic pop
#include <drm/drm_framebuffer.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_file.h>
#include <drm/drm_auth.h>
#include "ciuki_radeon_kms.h"
#include "linuxdrm.h"
#include "front.h"

#define FRONT_LEASES 8
static struct front_lease {
    struct linuxdrm_file *file;
    struct drm_framebuffer *fb;
    struct radeon_bo *bo;
    struct radeon_kms_front info;
    struct ttm_bo_kmap_obj map;
} fronts[FRONT_LEASES];
/* Never reset on device reload: an old descriptor cannot alias a new BO. */
static unsigned int serial;
static int accessing;

int radeon_kms_front_accessing(void) { return accessing; }
int radeon_kms_front_file_busy(const struct linuxdrm_file *file)
{
    for (unsigned i = 0; i < FRONT_LEASES; i++) if (fronts[i].file == file && file) return 1;
    return 0;
}
int radeon_kms_front_live(void)
{
    for (unsigned i = 0; i < FRONT_LEASES; i++) if (fronts[i].file) return 1;
    return 0;
}
static int same(const struct radeon_kms_front *a, const struct radeon_kms_front *b)
{
    return a && b && a->token == b->token && a->framebuffer == b->framebuffer &&
        a->crtc == b->crtc && a->width == b->width && a->height == b->height &&
        a->pitch == b->pitch && a->format == b->format && a->ttm_caching == b->ttm_caching &&
        a->physical == b->physical && a->bytes == b->bytes;
}
static struct front_lease *find(struct linuxdrm_file *file, const struct radeon_kms_front *info)
{
    for (unsigned i = 0; i < FRONT_LEASES; i++)
        if (fronts[i].file == file && file && same(&fronts[i].info, info)) return &fronts[i];
    return NULL;
}
static int live(struct linuxdrm_file *file, unsigned int crtc, struct drm_framebuffer *fb)
{
    struct linuxdrm_device *ld = radeon_kms_layer_device();
    struct drm_device *dd = linuxdrm_drm_device(ld);
    struct drm_file *df = linuxdrm_drm_file(file);
    struct linuxdrm_stats stats;
    if (!ld || !dd || !df || df->minor->dev != dd) return -ENODEV;
    if (linuxdrm_quarantined(ld) || linuxdrm_owner_lost(ld)) return -EIO;
    linuxdrm_get_stats(ld, &stats);
    if (stats.kms_policy != LINUXDRM_KMS_PROVIDER || !drm_is_current_master(df)) return -EACCES;
    struct drm_crtc *c = drm_crtc_find(dd, df, crtc);
    if (!c || !c->enabled || !c->primary || c->primary->fb != fb) return -ENODEV;
    return 0;
}
/* BO must already be reserved and pinned by the actual CRTC. */
static int describe(struct front_lease *f, struct radeon_kms_front *out)
{
    struct drm_framebuffer *fb = f->fb;
    struct radeon_bo *bo = f->bo;
    struct ttm_resource *r = bo->tbo.resource;
    unsigned int cpp = fb->format ? fb->format->cpp[0] : 0;
    if (!fb->format || fb->format->num_planes != 1 || fb->modifier != DRM_FORMAT_MOD_LINEAR ||
        (fb->format->format != DRM_FORMAT_XRGB8888 && fb->format->format != DRM_FORMAT_RGB565 &&
         fb->format->format != DRM_FORMAT_XRGB1555) || bo->tiling_flags ||
        !fb->width || !fb->height || !cpp || fb->width > ~0U / cpp ||
        fb->pitches[0] < fb->width * cpp || !r || r->mem_type != TTM_PL_VRAM ||
        !bo->tbo.pin_count || (bo->flags & RADEON_GEM_NO_CPU_ACCESS)) return -EINVAL;
    u64 bytes = (u64)fb->pitches[0] * fb->height;
    u64 offset = (u64)r->start << PAGE_SHIFT;
    u64 size = radeon_bo_size(bo);
    if (fb->offsets[0] > size || bytes > size - fb->offsets[0] ||
        offset > bo->rdev->mc.visible_vram_size || size > bo->rdev->mc.visible_vram_size - offset ||
        offset > ~0ULL - bo->rdev->mc.aper_base ||
        fb->offsets[0] > ~0ULL - (offset + bo->rdev->mc.aper_base) ||
        bytes > ~0ULL - (offset + bo->rdev->mc.aper_base + fb->offsets[0])) return -EINVAL;
    *out = (struct radeon_kms_front){.framebuffer = fb->base.id, .crtc = f->info.crtc,
        .width = fb->width, .height = fb->height, .pitch = fb->pitches[0], .format = fb->format->format,
        .ttm_caching = LINUXDRM_CACHING_WC, .physical = offset + bo->rdev->mc.aper_base + fb->offsets[0],
        .bytes = bytes, .token = f->info.token};
    return 0;
}
static int map(struct front_lease *f, void **pixels)
{
    struct radeon_bo *bo = f->bo;
    int e = ttm_bo_kmap(&bo->tbo, 0, bo->tbo.resource->num_pages, &f->map);
    if (e) return e;
    bool iomem = false;
    void *p = ttm_kmap_obj_virtual(&f->map, &iomem);
    const struct ttm_bus_placement *bus = &bo->tbo.resource->bus;
    if (!p || !iomem || !bus->is_iomem || bus->caching != ttm_write_combined ||
        bus->offset > ~0ULL - f->fb->offsets[0] ||
        bus->offset + f->fb->offsets[0] != f->info.physical) {
        ttm_bo_kunmap(&f->map);
        memset(&f->map, 0, sizeof(f->map));
        return -EINVAL;
    }
    void *at = (char *)p + f->fb->offsets[0];
    linuxdrm_u64 physical = 0;
    int applied = -1;
    e = linuxdrm_iomap_query(at, f->info.bytes, &physical, &applied);
    if (!e && physical != f->info.physical) e = -EINVAL;
    if (e) {
        ttm_bo_kunmap(&f->map);
        memset(&f->map, 0, sizeof(f->map));
        return e;
    }
    *pixels = at;
    return 0;
}
struct front_request {
    struct linuxdrm_file *file;
    unsigned int framebuffer, crtc;
    struct radeon_kms_front *out;
    const struct radeon_kms_front *info;
    radeon_kms_front_access_fn fn;
    void *ctx;
};
static int acquire(void *argument)
{
    struct front_request *q = argument;
    struct linuxdrm_device *ld = radeon_kms_layer_device();
    struct drm_device *dd = linuxdrm_drm_device(ld);
    struct drm_file *df = linuxdrm_drm_file(q->file);
    if (!dd || !df || df->minor->dev != dd) return -ENODEV;
    if (linuxdrm_quarantined(ld) || linuxdrm_owner_lost(ld)) return -EIO;
    if (!drm_is_current_master(df)) return -EACCES;
    unsigned i;
    for (i = 0; i < FRONT_LEASES && fronts[i].file; i++);
    if (i == FRONT_LEASES || serial == ~0U) return -ENOSPC;
    struct drm_framebuffer *fb = drm_framebuffer_lookup(dd, df, q->framebuffer);
    if (!fb) return -ENOENT;
    int e = live(q->file, q->crtc, fb);
    if (e || !fb->obj[0]) { drm_framebuffer_put(fb); return e ? e : -EINVAL; }
    struct radeon_bo *bo = gem_to_radeon_bo(fb->obj[0]);
    e = ttm_bo_reserve(&bo->tbo, false, true, NULL);
    if (e) { drm_framebuffer_put(fb); return e; }
    struct front_lease f = {.fb = fb, .bo = bo, .info = {.crtc = q->crtc}};
    e = describe(&f, &f.info);
    if (!e) e = radeon_bo_pin(bo, RADEON_GEM_DOMAIN_VRAM, NULL);
    if (!e) {
        void *pixels;
        e = map(&f, &pixels);
        if (!e) ttm_bo_kunmap(&f.map);
        memset(&f.map, 0, sizeof(f.map));
        if (e) radeon_bo_unpin(bo);
    }
    radeon_bo_unreserve(bo);
    if (e) { drm_framebuffer_put(fb); return e; }
    f.file = q->file;
    f.info.token = ++serial;
    fronts[i] = f;
    *q->out = f.info;
    return 0;
}
int radeon_kms_front_acquire_file(struct linuxdrm_file *file, unsigned int fb,
                                 unsigned int crtc, struct radeon_kms_front *out)
{
    if (accessing) return -EBUSY;
    if (!file || !fb || !crtc || !out) return -EINVAL;
    struct front_request q = {.file = file, .framebuffer = fb, .crtc = crtc, .out = out};
    return linuxdrm_call(acquire, &q);
}
static int access_front(void *argument)
{
    struct front_request *q = argument;
    struct front_lease *f = find(q->file, q->info);
    if (!f) return -EINVAL;
    int e = live(f->file, f->info.crtc, f->fb);
    if (e) return e;
    e = ttm_bo_reserve(&f->bo->tbo, false, true, NULL);
    if (e) return e;
    struct radeon_kms_front snapshot;
    e = describe(f, &snapshot);
    if (!e && !same(&snapshot, &f->info)) e = -EINVAL;
    if (!e && !dma_resv_test_signaled(f->bo->tbo.base.resv, DMA_RESV_USAGE_READ)) e = -EBUSY;
    void *pixels = NULL;
    /* Mapping/unmapping can enter platform hooks too. Keep native mutation
     * excluded through the complete reservation/mapping critical section. */
    accessing = 1;
    if (!e) e = map(f, &pixels);
    if (!e) {
        /* Pass a copy: even a caller casting away const cannot edit the
         * retained descriptor. No callback address outlives this call. */
        e = q->fn(q->ctx, pixels, &snapshot);
        if (!e) e = live(f->file, f->info.crtc, f->fb);
        /* The layer's wmb is a compiler barrier. Its full mb also drains
         * WC CPU stores before a later reservation owner submits GPU work. */
        mb();
        ttm_bo_kunmap(&f->map);
        memset(&f->map, 0, sizeof(f->map));
    }
    radeon_bo_unreserve(f->bo);
    accessing = 0;
    return e;
}
int radeon_kms_front_access_file(struct linuxdrm_file *file, const struct radeon_kms_front *info,
                                radeon_kms_front_access_fn fn, void *ctx)
{
    if (accessing) return -EBUSY;
    if (!file || !info || !fn) return -EINVAL;
    struct front_request q = {.file = file, .info = info, .fn = fn, .ctx = ctx};
    return linuxdrm_call(access_front, &q);
}
static int release(void *argument)
{
    struct front_request *q = argument;
    /* A layer BUG/hung operation retains all module state for this boot.
     * Owner-initiated loss instead follows its existing stopped-DMA and
     * fence-completion teardown before dropping BO references. */
    if (linuxdrm_quarantined(radeon_kms_layer_device())) return -EIO;
    struct front_lease *f = find(q->file, q->info);
    if (!f) return -EINVAL;
    int e = ttm_bo_reserve(&f->bo->tbo, false, true, NULL);
    if (e) return e;
    radeon_bo_unpin(f->bo);
    radeon_bo_unreserve(f->bo);
    drm_framebuffer_put(f->fb);
    memset(f, 0, sizeof(*f));
    return 0;
}
int radeon_kms_front_release_file(struct linuxdrm_file *file, const struct radeon_kms_front *info)
{
    if (accessing) return -EBUSY;
    if (!file || !info) return -EINVAL;
    struct front_request q = {.file = file, .info = info};
    return linuxdrm_call(release, &q);
}

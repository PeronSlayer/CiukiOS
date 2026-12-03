/* SPDX-License-Identifier: GPL-2.0-only
 * Linux v3.3 drm_agpsupport/agpgart semantics over the shared OS GART.
 * The owner supplies a requester-bound linuxdrm_agp, never a current-device
 * lookup. All calls are serialized with the port; no chipset/GATT duplicate. */
#include "port.h"
#include "../../linuxdrm/linuxdrm.h"

struct nv_agp_map { struct list_head link; void *ptr; u32 bytes; };
static const struct linuxdrm_agp *ops(struct ciuki_nv_port *p) { return p->io->agp; }

void ciuki_nv_agp_init(struct ciuki_nv_port *p, struct drm_device *dev)
{
    const struct linuxdrm_agp *a = ops(p);
    INIT_LIST_HEAD(&p->agp_memory);
    INIT_LIST_HEAD(&p->agp_maps);
    p->agp_bridge.port = p;
    if (!(dev->driver->driver_features & DRIVER_USE_AGP) || !a || !a->acquire || !a->release || !a->info ||
        !a->enable || !a->alloc || !a->bind || !a->unbind || !a->free || !a->flush ||
        !p->io->agp_map || !p->io->agp_unmap) return;
    struct linuxdrm_agp_info i = {0};
    if (a->info(a->ctx, &i) || i.cant_use_aperture || !i.aperture_base || !i.aperture_bytes ||
        (i.aperture_base & (PAGE_SIZE - 1)) || (i.aperture_bytes & ((1u << 20) - 1)) ||
        (u64)i.aperture_base + i.aperture_bytes > (1ULL << 32)) return;
    /* An aperture cannot overlap either of this device's BAR windows. */
    u64 end = (u64)i.aperture_base + i.aperture_bytes;
    if ((i.aperture_base < (u64)p->cfg.bar0 + CIUKI_NV_BAR0_BYTES && end > p->cfg.bar0) ||
        (i.aperture_base < (u64)p->cfg.bar1 + p->cfg.bar1_bytes && end > p->cfg.bar1)) return;
    struct ciuki_nv_agp_head *h = &p->agp_head;
    memset(h, 0, sizeof(*h));
    INIT_LIST_HEAD(&h->memory);
    h->bridge = &p->agp_bridge;
    h->base = i.aperture_base;
    h->page_mask = PAGE_MASK;
    h->agp_info = (struct agp_kern_info){.aper_base = i.aperture_base, .aper_size = i.aperture_bytes >> 20,
        .mode = i.mode, .cant_use_aperture = 0};
    dev->agp = h;
}

int drm_agp_acquire(struct drm_device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || dev != p->dev || !dev->agp || p->lost) return -ENODEV;
    if (dev->agp->acquired) return -EBUSY;
    int e = ops(p)->acquire(ops(p)->ctx);
    if (!e) dev->agp->acquired = 1;
    return e;
}
int drm_agp_info(struct drm_device *dev, struct drm_agp_info *out)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || dev != p->dev || !dev->agp || !dev->agp->acquired || p->lost || !out) return -ENODEV;
    struct linuxdrm_agp_info i = {0};
    int e = ops(p)->info(ops(p)->ctx, &i);
    if (e) return e;
    if (i.aperture_base != dev->agp->base || i.aperture_bytes != dev->agp->agp_info.aper_size * (1UL << 20) ||
        i.cant_use_aperture) return -EINVAL;
    if (i.max_memory_pages > UINT32_MAX / PAGE_SIZE || i.current_memory_pages > i.max_memory_pages)
        return -EOVERFLOW;
    *out = (struct drm_agp_info){.agp_version_major = i.version_major, .agp_version_minor = i.version_minor,
        .mode = i.mode, .aperture_base = i.aperture_base, .aperture_size = i.aperture_bytes,
        .memory_allowed = (unsigned long)i.max_memory_pages * PAGE_SIZE,
        .memory_used = (unsigned long)i.current_memory_pages * PAGE_SIZE,
        .id_vendor = i.vendor, .id_device = i.device};
    return 0;
}
int drm_agp_enable(struct drm_device *dev, struct drm_agp_mode mode)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || dev != p->dev || !dev->agp || !dev->agp->acquired || p->lost) return -ENODEV;
    int e = ops(p)->enable(ops(p)->ctx, (u32)mode.mode);
    if (!e) { dev->agp->enabled = 1; dev->agp->mode = mode.mode; }
    return e;
}
int drm_agp_release(struct drm_device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || dev != p->dev || !dev->agp || !dev->agp->acquired) return -ENODEV;
    if (p->lost) return -EIO;
    if (!list_empty(&p->agp_memory) || !list_empty(&p->agp_maps)) {
        ciuki_nv_fail(p, "agp_live_release");
        return -EBUSY;
    }
    ops(p)->release(ops(p)->ctx);
    if (p->io->agp_status && p->io->agp_status(p->io->ctx)) {
        ciuki_nv_fail(p, "agp_release");
        return -EIO;
    }
    dev->agp->acquired = dev->agp->enabled = 0;
    return 0;
}
void ciuki_nv_agp_fini(struct drm_device *dev)
{
    if (!dev->agp) return;
    if (dev->agp->acquired) (void)drm_agp_release(dev);
    if (!ciuki_nv_current->lost) dev->agp = NULL;
}

struct agp_memory *agp_allocate_memory(struct agp_bridge_data *bridge, size_t pages, u32 type)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || bridge != &p->agp_bridge || !p->dev || !p->dev->agp || !p->dev->agp->acquired || p->lost ||
        !pages || pages > p->agp_head.agp_info.aper_size * ((1UL << 20) / PAGE_SIZE) ||
        pages > SIZE_MAX / sizeof(struct page *) || pages > SIZE_MAX / sizeof(u32) ||
        (type != AGP_USER_MEMORY && type != AGP_USER_CACHED_MEMORY)) return NULL;
    struct agp_memory *m = kzalloc(sizeof(*m), GFP_KERNEL);
    if (!m) return NULL;
    m->pages = kcalloc(pages, sizeof(*m->pages), GFP_KERNEL);
    m->bus = kcalloc(pages, sizeof(*m->bus), GFP_KERNEL);
    if (!m->pages || !m->bus) { kfree(m->pages); kfree(m->bus); kfree(m); return NULL; }
    m->bridge = bridge; m->capacity = pages; m->type = type;
    list_add_tail(&m->link, &p->agp_memory);
    return m;
}
int agp_bind_memory(struct agp_memory *m, long start)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !m || m->bridge != &p->agp_bridge || p->lost || !p->agp_head.acquired || !p->agp_head.enabled)
        return -ENODEV;
    unsigned long total = p->agp_head.agp_info.aper_size * ((1UL << 20) / PAGE_SIZE);
    if (m->is_bound || start < 0 || !m->page_count || m->page_count > m->capacity ||
        m->page_count > total || (u64)start > total - m->page_count) return -EINVAL;
    for (unsigned long i = 0; i < m->page_count; i++) {
        if (!m->pages[i] || !m->pages[i]->bus || (m->pages[i]->bus & (PAGE_SIZE - 1))) return -EINVAL;
        m->bus[i] = m->pages[i]->bus;
    }
    const struct linuxdrm_agp *a = ops(p);
    int e = 0;
    if (!m->allocated) {
        e = a->alloc(a->ctx, (u32)m->capacity, m->type == AGP_USER_CACHED_MEMORY, &m->handle);
        if (e) return e;
        m->allocated = 1;
    }
    /* The platform writes CPU caches back before installing the GATT entries. */
    e = a->bind(a->ctx, m->handle, (u32)start, m->bus, (u32)m->page_count);
    if (!e) { m->is_bound = 1; m->start = start; }
    return e;
}
int agp_unbind_memory(struct agp_memory *m)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !m || m->bridge != &p->agp_bridge) return -EINVAL;
    if (p->lost) return -EIO;
    if (!m->is_bound) return 0;
    int e = ops(p)->unbind(ops(p)->ctx, m->handle);
    if (e) { ciuki_nv_fail(p, "agp_unbind"); return e; }
    m->is_bound = 0;
    return 0;
}
void agp_free_memory(struct agp_memory *m)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || !m || p->lost || m->bridge != &p->agp_bridge) return;
    if (m->is_bound && agp_unbind_memory(m)) return;
    if (m->allocated) {
        ops(p)->free(ops(p)->ctx, m->handle);
        if (p->io->agp_status && p->io->agp_status(p->io->ctx)) {
            ciuki_nv_fail(p, "agp_free");
            return;
        }
    }
    list_del(&m->link);
    kfree(m->pages); kfree(m->bus); kfree(m);
}
void ciuki_nv_agp_flush(void)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (p && !p->lost && p->agp_head.acquired && ops(p)->flush(ops(p)->ctx)) ciuki_nv_fail(p, "agp_flush");
}
void *ciuki_nv_agp_map(resource_size_t bus, unsigned long bytes)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || p->lost || !p->agp_head.acquired || !p->agp_head.enabled || !bytes || bytes > UINT32_MAX ||
        bus < p->agp_head.base || bus - p->agp_head.base >= p->agp_head.agp_info.aper_size * (1ULL << 20) ||
        bytes > p->agp_head.agp_info.aper_size * (1ULL << 20) - (bus - p->agp_head.base)) return NULL;
    struct nv_agp_map *m = kmalloc(sizeof(*m), GFP_KERNEL);
    if (!m) return NULL;
    m->ptr = p->io->agp_map(p->io->ctx, (u32)bus, (u32)bytes);
    if (!m->ptr) { kfree(m); return NULL; }
    m->bytes = (u32)bytes;
    list_add_tail(&m->link, &p->agp_maps);
    return m->ptr;
}
void ciuki_nv_agp_unmap(void *ptr)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || p->lost) return;
    struct nv_agp_map *m, *next;
    list_for_each_entry_safe(m, next, &p->agp_maps, link) if (m->ptr == ptr) {
        p->io->agp_unmap(p->io->ctx, ptr, m->bytes);
        list_del(&m->link); kfree(m);
        return;
    }
}

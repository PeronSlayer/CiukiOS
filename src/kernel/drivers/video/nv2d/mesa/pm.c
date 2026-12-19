/* SPDX-License-Identifier: GPL-2.0-only
 * Retained v3.3 PCI PM. Original nouveau owns engine/object/mode restore;
 * this boundary owns native CPU aliases and pinned VRAM/AGP lifetimes.
 */
#include "port.h"
#include "nouveau_drv.h"
#include <linux/rbtree.h>

struct pm_bo {
    struct ttm_buffer_object *bo;
    void *backup;
    unsigned long bytes;
    bool mapped, live_map;
    int pins;
};
struct ciuki_nv_pm {
    volatile uint8_t *heap;
    unsigned count;
    bool routed, released;
    struct pm_bo objects[];
};

void ciuki_nv_pm_discard(struct ciuki_nv_port *p)
{
    struct ciuki_nv_pm *pm = p->pm;
    if (!pm || p->lost) return;
    for (unsigned i = 0; i < pm->count; i++) {
        kfree(pm->objects[i].backup);
        ttm_bo_unref(&pm->objects[i].bo);
    }
    kfree(pm); p->pm = NULL;
}
int ciuki_nv_pm_stage(struct ciuki_nv_port *p)
{
    if (p->pm || p->pm_sleep || p->pm_transition || (!p->scanout && !(p->display_files && p->display_paused)) || !p->cfg.display_only ||
        !p->io->heap_release || !p->io->heap_acquire || !p->io->pci_read || !p->io->pci_write) return -EOPNOTSUPP;
    struct drm_nouveau_private *priv = p->dev->dev_private;
    int ret = ciuki_nv_scanout_drain(p);
    if (ret) return ret;
    ciuki_nv_run_work(1);
    if (!list_empty(&priv->ttm.bdev.ddestroy)) return -EBUSY;
    unsigned count = 0;
    struct rb_node *node;
    for (node = rb_first(&priv->ttm.bdev.addr_space_rb); node; node = rb_next(node)) {
        if (++count > (SIZE_MAX - sizeof(struct ciuki_nv_pm)) / sizeof(struct pm_bo)) return -EOVERFLOW;
    }
    /* Every nouveau allocation is a type_device BO in this tree. The
     * original global diagnostic counter is not an ownership oracle:
     * v3.3 transfer ghosts decrement it without a matching increment. */
    if (!count) return -EIO;
    struct ciuki_nv_pm *pm = kzalloc(sizeof(*pm) + count * sizeof(struct pm_bo), GFP_KERNEL);
    if (!pm) return -ENOMEM;
    pm->heap = p->cfg.heap; pm->routed = p->irq_routed; p->pm = pm;
    unsigned long total = 0;
    for (node = rb_first(&priv->ttm.bdev.addr_space_rb); node; node = rb_next(node)) {
        struct ttm_buffer_object *bo = rb_entry(node, struct ttm_buffer_object, vm_rb);
        struct nouveau_bo *nvbo = nouveau_bo(bo);
        struct pm_bo *saved = &pm->objects[pm->count++];
        ttm_bo_reference(bo); saved->bo = bo;
        saved->mapped = nvbo->kmap.virtual != NULL; saved->pins = nvbo->pin_refcnt;
        if (bo->mem.mem_type != TTM_PL_VRAM || nvbo == p->reserve_low || nvbo == p->reserve_high) continue;
        if (bo->offset < p->cfg.heap_first || bo->mem.size > p->cfg.heap_bytes ||
            bo->offset - p->cfg.heap_first > p->cfg.heap_bytes - bo->mem.size ||
            total > p->cfg.heap_bytes - bo->mem.size) { ret = -EIO; break; }
        total += bo->mem.size; saved->bytes = bo->mem.size;
        saved->backup = kmalloc(saved->bytes, GFP_KERNEL);
        if (!saved->backup) { ret = -ENOMEM; break; }
    }
    if (ret) { ciuki_nv_pm_discard(p); return ret; }
    /* These maps must not survive original VRAM eviction. Pinned channel
     * maps stay until the original channel idle has emitted its last fence. */
    ret = p->display_files ? 0 : ciuki_nv_scanout_pm_detach(p);
    if (ret) { ciuki_nv_pm_discard(p); return ret; }
    for (unsigned i = 0; i < pm->count; i++) {
        struct nouveau_bo *bo = nouveau_bo(pm->objects[i].bo);
        if (!bo->pin_refcnt && bo->kmap.virtual) nouveau_bo_unmap(bo);
    }
    return 0;
}
int ciuki_nv_pm_quiet(struct drm_device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || p->dev != dev || !p->pm || p->lost) return -EIO;
    p->pm_transition = true;
    return 0;
}
/* Called by the original suspend after engines and GPU objects are saved,
 * but before PCI decode disappears. No original wait can now change a BO. */
int ciuki_nv_pm_snapshot(struct drm_device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || p->dev != dev || !p->pm || p->lost) return -EIO;
    struct ciuki_nv_pm *pm = p->pm;
    for (unsigned i = 0; i < pm->count; i++) {
        struct pm_bo *saved = &pm->objects[i];
        struct nouveau_bo *bo = nouveau_bo(saved->bo);
        saved->live_map = bo->kmap.virtual != NULL;
        if (saved->backup && bo->bo.mem.mem_type == TTM_PL_VRAM) {
            if (!bo->kmap.virtual && nouveau_bo_map(bo)) return -ENOMEM;
            memcpy_fromio(saved->backup, bo->kmap.virtual, saved->bytes);
        } else { kfree(saved->backup); saved->backup = NULL; }
        if (bo->kmap.virtual) nouveau_bo_unmap(bo);
    }
    if (!list_empty(&p->agp_maps)) return -EBUSY;
    return ciuki_nv_irq_detach(p);
}
/* PCI decode/DMA is disabled before this hook; preserve requester authority
 * and page handles, while removing the GATT entries for the platform sleep. */
int ciuki_nv_pm_release(struct drm_device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || p->dev != dev || !p->pm || p->lost) return -EIO;
    p->pm_sleep = true; /* PCI decode is already disabled, including failed handoff unwinds. */
    struct agp_memory *m;
    list_for_each_entry(m, &p->agp_memory, link) if (m->is_bound) {
        m->pm_bound = true;
        if (agp_unbind_memory(m)) return -EIO;
    }
    int ret = p->io->heap_release(p->io->ctx);
    if (ret) return ret;
    p->cfg.heap = NULL; p->pm->released = true; p->pm_sleep = true;
    return p->lost ? -EIO : 0;
}
int ciuki_nv_pm_resume_begin(struct drm_device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || p->dev != dev || !p->pm || !p->pm_sleep || p->pci_d3 || p->lost || p->pdev.state_saved) return -EIO;
    p->pm_sleep = false;
    return 0;
}
/* Rename only the original PCI resume call. Initial BIOS initialization
 * retains its existing wrapper and loader behavior. */
int ciuki_nv_pm_run_vbios_init(struct drm_device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || p->dev != dev || !p->pm || !p->pm->released || p->cfg.heap) return -EBUSY;
    p->in_bios = true; p->bios_error = 0;
    int ret = nouveau_run_vbios_init(dev);
    p->in_bios = false;
    if (!ret && p->bios_error) ret = p->bios_error;
    if (!ret && !p->lost) {
        volatile uint8_t *heap = NULL;
        ret = p->io->heap_acquire(p->io->ctx, p->cfg.heap_first, p->cfg.heap_bytes, &heap);
        if (!ret && heap != p->pm->heap) ret = -EIO; /* retained channel CPU pointers use this VA */
        if (!ret) p->cfg.heap = heap;
    }
    return p->lost ? -EIO : ret;
}
int ciuki_nv_pm_restore_backing(struct drm_device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    if (!p || p->dev != dev || !p->pm || !p->cfg.heap) return -EINVAL;
    struct agp_memory *m;
    list_for_each_entry(m, &p->agp_memory, link) if (m->pm_bound) {
        int ret = agp_bind_memory(m, m->start);
        if (ret) return ret;
        m->pm_bound = false;
    }
    for (unsigned i = 0; i < p->pm->count; i++) {
        struct pm_bo *saved = &p->pm->objects[i];
        struct nouveau_bo *bo = nouveau_bo(saved->bo);
        if ((saved->live_map || saved->backup) && nouveau_bo_map(bo)) return -ENOMEM;
        if (saved->backup) memcpy_toio(bo->kmap.virtual, saved->backup, saved->bytes);
        if (!saved->live_map && bo->kmap.virtual) nouveau_bo_unmap(bo);
    }
    return p->lost ? -EIO : 0;
}
int ciuki_nv_pm_irq_postinstall(struct drm_device *dev)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    int ret = p->pm && p->pm->routed ? ciuki_nv_irq_reattach(p) : 0;
    if (!ret) ret = nouveau_irq_postinstall(dev);
    if (!ret) p->pm_transition = false;
    return p->lost ? -EIO : ret;
}
int ciuki_nv_pm_finish(struct ciuki_nv_port *p)
{
    if (!p->pm || p->pm_sleep || p->pm_transition || p->pci_d3 || p->lost) return -EIO;
    for (unsigned i = 0; i < p->pm->count; i++) {
        struct pm_bo *saved = &p->pm->objects[i];
        struct nouveau_bo *bo = nouveau_bo(saved->bo);
        if (saved->mapped && !bo->kmap.virtual && nouveau_bo_map(bo)) return -ENOMEM;
        /* Original CRTC restoration may accumulate its owned scanout pins;
         * the native scanout transaction normalizes them on restore. Other
         * pinned objects retain their exact placement and authority. */
        if (bo->pin_refcnt < saved->pins) return -EIO;
        while (saved->pins > 0 && bo->pin_refcnt > saved->pins)
            if (nouveau_bo_unpin(bo)) return -EIO;
    }
    ciuki_nv_pm_discard(p);
    ciuki_nv_environment_poll(p);
    return 0;
}

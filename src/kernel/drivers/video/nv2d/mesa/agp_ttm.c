/* SPDX-License-Identifier: GPL-2.0-only
 * Original v3.3 TTM AGP backend, with two lifetime repairs in glue:
 * - release the previous unbound agp_memory before another bind allocates;
 * - destroy both a still-bound mapping and its resulting unbound record.
 * The v3.3 tt_init already destroys on page-directory allocation failure.
 * Never double-free that path. Upstream source bytes remain unchanged. */
#include "port.h"
#include "ttm/ttm_bo_driver.h"
#define ttm_agp_tt_create ciuki_nv_linux_ttm_agp_tt_create
#include "../../../../../../third_party/linux-nouveau-3.3/drivers/gpu/drm/ttm/ttm_agp_backend.c"
#undef ttm_agp_tt_create

static int nv_agp_bind(struct ttm_tt *ttm, struct ttm_mem_reg *mem)
{
    struct ttm_agp_backend *b = container_of(ttm, struct ttm_agp_backend, ttm);
    if (b->mem) {
        int e = ttm_agp_unbind(ttm);
        if (e || ciuki_nv_current->lost) return e ? e : -EIO;
        if (b->mem) {
            e = ttm_agp_unbind(ttm);
            if (e || ciuki_nv_current->lost) return e ? e : -EIO;
        }
    }
    return ttm_agp_bind(ttm, mem);
}
/* ttm_tt_unbind BUG_ONs a nonzero callback result. Containment has already
 * disabled DMA and rooted all backing in port.allocations; acknowledge only
 * TTM's logical state transition on that path, retaining the real AGP binding.
 * No subsequent hardware operation or backing release can pass p->lost. */
static int nv_agp_unbind(struct ttm_tt *ttm)
{
    int e = ttm_agp_unbind(ttm);
    return ciuki_nv_current->lost ? 0 : e;
}
static void nv_agp_destroy(struct ttm_tt *ttm)
{
    if (ciuki_nv_current->lost) return;
    struct ttm_agp_backend *b = container_of(ttm, struct ttm_agp_backend, ttm);
    if (b->mem) {
        if (ttm_agp_unbind(ttm) || ciuki_nv_current->lost) return;
        if (b->mem && (ttm_agp_unbind(ttm) || ciuki_nv_current->lost)) return;
    }
    ttm_agp_destroy(ttm);
}
static struct ttm_backend_func nv_agp_func = {
    .bind = nv_agp_bind, .unbind = nv_agp_unbind, .destroy = nv_agp_destroy,
};
struct ttm_tt *ttm_agp_tt_create(struct ttm_bo_device *dev, struct agp_bridge_data *bridge,
                                unsigned long size, uint32_t flags, struct page *dummy)
{
    struct ttm_tt *ttm = ciuki_nv_linux_ttm_agp_tt_create(dev, bridge, size, flags, dummy);
    if (ttm) ttm->func = &nv_agp_func;
    return ttm;
}

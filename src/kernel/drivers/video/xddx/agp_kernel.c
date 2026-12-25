/* Shared kernel AGP provider for native XDDX owners.
 * Kept outside the X server/DDX compilation: those objects use callbacks,
 * never kernel AGP imports. SPDX-License-Identifier: MIT */
#include "include/services.h"
#include <ciuki/agp.h>
static int kernel_agp_info(void *ctx, struct xddx_agp_info *out)
{
    (void)ctx;
    if (!out) return -22;
    struct ciuki_agp_info info;
    int e = ciuki_agp_gart_info(&info);
    if (e) return e;
    /* AGPIOC_INFO (frontend.c): bridge_id = vendor | device << 16;
     * pg_total = pg_system = max_memory, pg_used = current_memory.
     * xddx uses bytes for aperture size (the driver's offset validation). */
    *out = (struct xddx_agp_info){ .bridge_id = info.bridge_vendor | (uint32_t)info.bridge_device << 16,
        .mode = info.mode, .base = info.aperture_base, .size = info.aperture_bytes,
        .total_pages = info.memory_allowed >> 12, .system_pages = info.memory_allowed >> 12,
        .used_pages = info.memory_used >> 12 };
    return 0;
}
static int kernel_agp_acquire(void *ctx) { (void)ctx; return ciuki_agp_drm_acquire(); }
static int kernel_agp_release(void *ctx) { (void)ctx; return ciuki_agp_drm_release(); }
static int kernel_agp_alloc(void *ctx, uint32_t bytes, unsigned type, uint32_t *physical)
{
    (void)ctx;
    uint32_t handle;
    int e = ciuki_agp_drm_alloc_typed(bytes, type, &handle, physical);
    return e ? e : (int)handle; /* upstream AGP keys are bounded by MAXKEY */
}
static int kernel_agp_free(void *ctx, int key)
{ (void)ctx; return key < 0 ? -22 : ciuki_agp_drm_free((uint32_t)key); }
static int kernel_agp_bind(void *ctx, int key, uint32_t offset)
{ (void)ctx; return key < 0 || (offset & 4095u) ? -22 : ciuki_agp_drm_bind((uint32_t)key, offset, NULL); }
static int kernel_agp_unbind(void *ctx, int key)
{ (void)ctx; return key < 0 ? -22 : ciuki_agp_drm_unbind((uint32_t)key); }
int xddx_kernel_agp_services(struct xddx_services *s)
{
    if (!s) return -22;
    if (s->agp_info || s->agp_acquire || s->agp_release || s->agp_alloc ||
        s->agp_free || s->agp_bind || s->agp_unbind) return -16;
    if (!ciuki_agp_gart_info || !ciuki_agp_drm_acquire || !ciuki_agp_drm_release ||
        !ciuki_agp_drm_alloc_typed || !ciuki_agp_drm_free || !ciuki_agp_drm_bind ||
        !ciuki_agp_drm_unbind) return -19;
    struct ciuki_agp_info info;
    int e = ciuki_agp_gart_info(&info);
    if (e) return e;
    s->agp_info = kernel_agp_info; s->agp_acquire = kernel_agp_acquire;
    s->agp_release = kernel_agp_release; s->agp_alloc = kernel_agp_alloc;
    s->agp_free = kernel_agp_free; s->agp_bind = kernel_agp_bind; s->agp_unbind = kernel_agp_unbind;
    return 0;
}

/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 2-3: internal interface between the thin TTM adapter
 * (ttm.c) and the device glue (device.c, port.c). Round 3: the GEM,
 * dma-fence and dma-resv services are the shared layer's compiled upstream
 * units (src/kernel/drivers/video/linuxdrm); only TTM is still the
 * family's adapter until the layer compiles drivers/gpu/drm/ttm
 * (gpu-platform-complete.md 4.4; design f7-family-radeon-r300.md 10.3 and
 * 11). Linux types: include after include/ciuki_radeon_kms_ldrm.h. */
#ifndef CIUKI_RADEON_KMS_ADAPTER_H
#define CIUKI_RADEON_KMS_ADAPTER_H

struct radeon_kms_adapter_counters {
    u64 bo_live;        /* TTM objects initialised and not yet destroyed */
    u64 bo_delayed;     /* objects on a device's delayed-destroy list */
    u64 tt_pages;       /* pages the TT pool holds */
    u64 moves, memcpy_moves, evictions, multihops;
    u64 maps_live, revokes;
};
extern struct radeon_kms_adapter_counters ciuki_radeon_kms_adapter;

/* ttm.c: VRAM window the VRAM range manager allocates from (pages), and the
 * TT pool budget (pages); set by device.c before the bind. */
void ciuki_radeon_kms_ttm_limits(unsigned long heap_first_pfn, unsigned long heap_end_pfn, unsigned long tt_pool_pages);
/* ttm.c: run the delayed-destroy list now (remove_all: wait for idle,
 * bounded); returns true when it is empty. */
bool ciuki_radeon_kms_ttm_flush(struct ttm_device *bdev, bool remove_all);

/* device.c: the D3 mapping table. Revoke every client mapping of an object
 * (ttm_bo_unmap_virtual), or of a client (obj NULL). */
void ciuki_radeon_kms_revoke(struct drm_gem_object *obj, struct drm_file *file);

/* port.c: platform pieces the glue needs. */
void ciuki_radeon_kms_unmap_client(void *client, u64 offset, unsigned int pages);
#endif

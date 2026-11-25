/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 2: internal interface between the thin service adapters
 * (fence.c, ttm.c, gem.c) and the device glue (device.c, port.c). The
 * adapters implement the subset of the Linux v6.1.100 dma-fence, dma-resv,
 * TTM and GEM services the radeon units call, with the upstream semantics
 * stated next to each function, until fx-gpuplat compiles those services
 * once for every whole-module port (docs/design/gpu-platform-complete.md
 * 4.3-4.5). The list of adapter functions and their upstream replacements is
 * docs/design/f7-family-radeon-r300.md section 10.3. Linux types: include
 * after include/ciuki_radeon_kms_linux.h. */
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
 * TT pool budget (pages); set by device.c before radeon_device_init. */
void ciuki_radeon_kms_ttm_limits(unsigned long heap_first_pfn, unsigned long heap_end_pfn, unsigned long tt_pool_pages);
/* ttm.c: run the delayed-destroy list now (remove_all: wait for idle,
 * bounded); returns true when it is empty. */
bool ciuki_radeon_kms_ttm_flush(struct ttm_device *bdev, bool remove_all);

/* gem.c: the offset manager of the device, its lookup, and the D3 mapping
 * table. */
struct drm_vma_offset_manager *ciuki_radeon_kms_vma_manager_create(void);
void ciuki_radeon_kms_vma_manager_destroy(struct drm_vma_offset_manager *mgr);
struct drm_vma_offset_node *ciuki_radeon_kms_vma_lookup(struct drm_vma_offset_manager *mgr, u64 start_page, u64 pages);
/* Revoke every client mapping of bo (ttm_bo_unmap_virtual), of one client
 * and object (handle close), or of a client (file close; obj NULL). */
void ciuki_radeon_kms_revoke(struct drm_gem_object *obj, struct drm_file *file);
int ciuki_radeon_kms_map_add(struct drm_file *file, void *client, struct ttm_buffer_object *bo, u64 offset, u32 pages);
int ciuki_radeon_kms_map_remove(struct drm_file *file, u64 offset);
bool ciuki_radeon_kms_handles_init(struct drm_file *file);

/* port.c: platform pieces the adapters need. */
void ciuki_radeon_kms_unmap_client(void *client, u64 offset, unsigned int pages);
#endif

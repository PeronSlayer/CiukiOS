/* Authenticated DRI1 SAREA mappings through the shared VM boundary.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DRM_SHARED_MAP_H
#define CIUKI_DRM_SHARED_MAP_H
#include <ciuki/abi.h>
#include <ciuki/ckm_export.h>
struct drm_shared_map;
/* Backing is a page-aligned, contiguous kernel RAM allocation held by the
 * caller until close succeeds. The service never maps a device BAR. */
CKM_EXPORT struct drm_shared_map *drm_shared_map_create(void *backing, uint32_t bytes);
CKM_EXPORT int drm_shared_map_control(struct drm_shared_map *, uint32_t pid, uint32_t command, void *, uint32_t bytes);
/* Ends the original area: a view the client's live process still holds alone
 * is revoked to private zero pages and keeps the record until its last
 * reference (fx-chromefin part 14: a lost device's library reads it without
 * a fault; its process's UNMAP through a later record of the same service
 * removes it); otherwise it is unmapped. Inherited aliases keep close busy
 * until their VM references end; no callback in a loadable module outlives
 * its client. */
CKM_EXPORT int drm_shared_map_close(struct drm_shared_map *);
#endif

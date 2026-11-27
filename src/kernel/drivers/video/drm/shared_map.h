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
/* Unmaps the original area. Inherited aliases keep close busy until their
 * VM references end; no callback in a loadable module outlives its client. */
CKM_EXPORT int drm_shared_map_close(struct drm_shared_map *);
#endif

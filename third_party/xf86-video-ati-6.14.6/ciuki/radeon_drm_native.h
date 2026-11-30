/* Private KMS DDX activation lease. SPDX-License-Identifier: MIT */
#ifndef CIUKI_RADEON_DDX_DRM_NATIVE_H
#define CIUKI_RADEON_DDX_DRM_NATIVE_H
int ciuki_radeon_drm_begin(unsigned int pid, unsigned int generation);
int ciuki_radeon_drm_end(void);
/* The server process's exit: its DRM views, then its files, then end. */
int ciuki_radeon_drm_exit(void);
int ciuki_radeon_drm_event_ready(int fd);
#endif

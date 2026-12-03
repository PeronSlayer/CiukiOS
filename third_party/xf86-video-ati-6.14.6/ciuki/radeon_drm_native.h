/* Private KMS DDX activation lease. SPDX-License-Identifier: MIT */
#ifndef CIUKI_RADEON_DDX_DRM_NATIVE_H
#define CIUKI_RADEON_DDX_DRM_NATIVE_H
/* fx-gpumerge round 6: the shared libdrm core's file operations over the
 * bound RADEON.CKM transport (radeon_drm_transport.c). A server's services
 * carry them (struct xddx_services.drm) before begin. */
struct xddx_drm_ops;
extern const struct xddx_drm_ops ciuki_radeon_drm_ops;
int ciuki_radeon_drm_begin(unsigned int pid, unsigned int generation);
int ciuki_radeon_drm_end(void);
/* The server process's exit: its DRM views, then its files, then end. */
int ciuki_radeon_drm_exit(void);
int ciuki_radeon_drm_event_ready(int fd);
/* The transport token of a libdrm descriptor (-9: none), for the
 * transport's own calls on that file (the front lease). */
int ciuki_radeon_drm_transport_fd(int fd);
#endif

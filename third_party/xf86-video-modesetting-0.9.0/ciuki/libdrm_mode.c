/* libdrm 2.4.110's KMS wrappers (xf86drmMode.c) for the modesetting DDX,
 * on the native DRM personality (xddx/drm.c), as the nouveau port's
 * private libdrm does (third_party/xf86-video-nouveau-1.0.1/ciuki). The
 * release source is included unchanged. Filesystem enumeration belongs to
 * the provider, not Linux sysfs: the real drmCheckModesettingSupported is
 * the GETRESOURCES check in xddx/drm.c, and drmHandleEvent/drmModeRmFB are
 * xddx/drm.c's. SPDX-License-Identifier: MIT */
#include "native_libc.h"
#include "xf86drm.h"
#include "xf86drmMode.h"
#undef __linux__
#define drmCheckModesettingSupported msddx_libdrm_unused_sysfs_check
#define drmHandleEvent msddx_libdrm_unused_handle_event
#define drmModeRmFB msddx_libdrm_unused_rmfb
#define read xddx_drm_read
#include "../../libdrm-2.4.110/xf86drmMode.c"

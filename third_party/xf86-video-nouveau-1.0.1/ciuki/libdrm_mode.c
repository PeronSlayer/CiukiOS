/* Filesystem enumeration belongs to the provider, not Linux sysfs. The
 * real drmCheckModesettingSupported uses GETRESOURCES in xddx/drm.c.
 * Every KMS wrapper below remains the release source. */
#include "native_libc.h"
#include "xf86drm.h"
#include "xf86drmMode.h"
#undef __linux__
#define drmCheckModesettingSupported nouveau_ddx_unused_sysfs_check
#define drmHandleEvent nouveau_ddx_unused_handle_event
#define drmModeRmFB nouveau_ddx_unused_rmfb
#define read xddx_drm_read
#include "../../libdrm-2.4.110/xf86drmMode.c"

/* Complete libdrm 2.4.110 legacy ioctl wrappers on the one native core.
 * No kernel capability is implied by these entry points.
 * SPDX-License-Identifier: MIT */
#include "xddx_dri.h"
#include "xddx_drm.h"
#include <errno.h>
#include <limits.h>
#include <sys/mman.h>
#include <string.h>
#undef errno
#define errno (*xddx_errno_location())
#define drm_public
#define DRM_DMA_RETRY 16
#define memclear(s) memset(&(s), 0, sizeof(s))
#define drm_mmap xddx_mmap
#define drm_munmap xddx_munmap
#include "gen/drm_legacy.c.inc"

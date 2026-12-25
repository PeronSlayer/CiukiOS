/* Private native bindings for the original libdrm legacy client routines.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_DRM_LEGACY_H
#define XDDX_DRM_LEGACY_H
#include "xddx_dri.h"
#include "xddx_drm.h"
#include <string.h>
#include <errno.h>
#undef errno
#define errno (*xddx_errno_location())
#ifndef drm_public
#define drm_public
#endif
#define drm_mmap xddx_mmap
#define drm_munmap xddx_munmap
#ifndef PROT_READ
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_SHARED 1
#define MAP_FAILED ((void *)-1)
#endif
#endif

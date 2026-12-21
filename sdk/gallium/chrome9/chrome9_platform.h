/* SPDX-License-Identifier: MIT
 * fx-chromeh6 part 4: forced (-include) into every libchrome9 unit
 * (sdk/gallium/build.py chrome9_commands). The Chrome9 driver is its own
 * winsys and reaches its DRM descriptor with mmap(2)/munmap(2) (buffer
 * object maps, chrome9_drm.c) and ioctl(2) (every request, chrome9_drm.c and
 * the units that call it; QUERY open-codes the EINTR/EAGAIN restart itself,
 * chrome9_drm.c chrome9_query_ioctl). drm_platform.h binds mmap/munmap to the
 * module's libdrm personality; ioctl is bound by drm_platform_ioctl.h, one
 * attempt with ioctl(2)'s return convention (libdrm.c cg_drm_ioctl), as the
 * driver's raw ioctl calls expect, instead of drm_platform.h's drmIoctl
 * binding with its restarts. The upstream files are compiled unchanged. */
#ifndef CG_CHROME9_PLATFORM_H
#define CG_CHROME9_PLATFORM_H
#include "../drm_platform.h"
#undef ioctl
#include "../drm_platform_ioctl.h"
#endif

/* libdrm 2.4.110 xf86drmMode.c for the Intel UXA composition (fx-intelops
 * round 3), the release source as nouveau's ciuki/libdrm_mode.c includes
 * it: the server's libdrm core (xddx/drm.c) carries drmIoctl, drmHandleEvent
 * and drmCheckModesettingSupported (GETRESOURCES over the provider's file),
 * so this unit's sysfs check and event reader are renamed out of the way;
 * read() is the DRM file's event read. Filesystem enumeration (the sysfs
 * paths under __linux__) belongs to the provider. SPDX-License-Identifier: MIT */
#include "config.h"
#include "xf86drm.h"
#include "xf86drmMode.h"
#undef __linux__
#define drmCheckModesettingSupported intel_uxa_unused_sysfs_check
#define drmHandleEvent intel_uxa_unused_handle_event
/* fx-vialand: the shared core also owns drmModeRmFB since fx-chromefin
 * (xddx/drm.c, the whole xf86drmMode.c 318-321 wrapper); the DDX's calls
 * bind that one, as nouveau's ciuki/libdrm_mode.c does (PATCHES.md). */
#define drmModeRmFB intel_uxa_unused_rmfb
#include "../../../libdrm-2.4.110/xf86drmMode.c"

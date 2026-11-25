/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5): bindings seen only by the R100 (radeon/) translation units,
 * which include the Makefile's RADEON_COMMON_SOURCES and CS_SOURCES shared
 * with the R200 driver. Register, status and GART maps are private RAM
 * images (radeon.c), never device memory. */
#ifndef CM_RADEON_PLATFORM_H
#define CM_RADEON_PLATFORM_H
#define driDriverAPI cm_radeon_driDriverAPI
#define __driDriverExtensions cm_radeon_driDriverExtensions
#define __driConfigOptions cm_radeon_driConfigOptions
#define drmMap cm_radeon_map
#define drmMapBufs cm_radeon_map_buffers
#define drmUnmapBufs cm_radeon_unmap_buffers
/* common/vblank.h DO_USLEEP yields with sched_yield, which the CiukiOS
 * SDK libc lacks; the adapter supplies the runtime yield (as mga). */
int cm_radeon_yield(void);
#define sched_yield cm_radeon_yield
/* fx-legacydrm round 5 (lead decision R4-1 (b)): Mesa's legacy BO manager
 * waits for a buffer's age by spinning on the register map's
 * GUI_SCRATCH_REG3 with usleep(10) (radeon_bo_legacy.c legacy_wait_pending,
 * 227-242). In Linux the map is the device's MMIO; here it is a RAM copy
 * (radeon.c), which the adapter's usleep refreshes through the kernel's
 * CIUKI_DRM_AGES before sleeping. No upstream line changes. */
#define usleep cm_radeon_usleep
#endif

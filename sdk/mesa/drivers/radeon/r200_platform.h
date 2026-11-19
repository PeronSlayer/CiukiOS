/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5): bindings seen only by the R200 (r200/) translation units.
 * The R200 Makefile compiles radeon_screen.c and radeon_span.c with
 * RADEON_R200; their external names are namespaced here so both drivers
 * link into one static library. The remaining common units are the
 * byte-identical copies compiled once from radeon/ (recipe.py). */
#ifndef CM_R200_PLATFORM_H
#define CM_R200_PLATFORM_H
#define driDriverAPI cm_r200_driDriverAPI
#define __driDriverExtensions cm_r200_driDriverExtensions
#define __driConfigOptions cm_r200_driConfigOptions
#define radeonDestroyBuffer cm_r200_radeonDestroyBuffer
#define radeonInitSpanFuncs cm_r200_radeonInitSpanFuncs
#define drmMap cm_radeon_map
#define drmMapBufs cm_radeon_map_buffers
#define drmUnmapBufs cm_radeon_unmap_buffers
/* common/vblank.h DO_USLEEP yields with sched_yield, which the CiukiOS
 * SDK libc lacks; the adapter supplies the runtime yield (as mga). */
int cm_radeon_yield(void);
#define sched_yield cm_radeon_yield
#if defined(CIUKI_MESA_PE) || defined(__CIUKIOS__)
/* r200_texstate.c uses the BSD `uint` that glibc <sys/types.h> declares;
 * neither the CiukiOS SDK libc nor the Wine CRT headers of the PE
 * personality do. */
typedef unsigned int uint;
#endif
#endif

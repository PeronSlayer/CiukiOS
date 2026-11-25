/* SPDX-License-Identifier: MIT
 * fx-nv30: forced into the four libdrm 2.4.110 libdrm_nouveau units only
 * (sdk/gallium/build.py LIBDRM_NOUVEAU). libdrm_macros.h:57-60 maps a GEM
 * object with drm_mmap/drm_munmap, which are mmap/munmap on the device
 * descriptor (nouveau.c:879 nouveau_bo_map, :630 nouveau_bo_del). CiukiOS
 * maps buffer objects through its DRM device, not through mmap(2) on a
 * device node, so the two calls are bound to the personality (drm.c,
 * cg_drm.h MAP/UNMAP). The upstream files are compiled unchanged. */
#ifndef CG_NOUVEAU_PLATFORM_H
#define CG_NOUVEAU_PLATFORM_H
#include <stddef.h>
#include <stdint.h>
#include <sys/mman.h> /* declared first, so the macros below never rename the prototypes */
void *cg_drm_mmap(void *, size_t, int, int, int, uint64_t);
int cg_drm_munmap(void *, size_t);
#define mmap(a, s, p, f, fd, o) cg_drm_mmap((a), (s), (p), (f), (fd), (uint64_t)(o))
#define munmap(a, s) cg_drm_munmap((a), (s))
#endif

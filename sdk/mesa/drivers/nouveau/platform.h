/* SPDX-License-Identifier: MIT
 * fx-mesanv: forced into the Mesa 7.11.2 nouveau_vieux and libdrm 2.4.33
 * libdrm_nouveau translation units only (recipe.py). It namespaces the DRI
 * driver's loader symbols (several classic drivers live in one static
 * library) and binds the three libdrm operations that are not device
 * commands to the static CiukiOS personality (nouveau.c):
 *  - drmIoctl: the core DRM GEM_CLOSE/GEM_FLINK/GEM_OPEN ioctls;
 *  - mmap/munmap of a GEM object's map_handle (nouveau_bo_kmap/kfree): a
 *    private RAM shadow kept coherent with the kernel object by copied
 *    BO_WRITE/BO_READ records; no client ever maps VRAM, GART or MMIO.
 * Upstream files are compiled unchanged. */
#ifndef CM_NOUVEAU_PLATFORM_H
#define CM_NOUVEAU_PLATFORM_H
#include <stddef.h>
#include <stdint.h>
#define driDriverAPI cm_nouveau_driDriverAPI
#define __driDriverExtensions cm_nouveau_driDriverExtensions
#define drmIoctl cm_nouveau_drm_ioctl
/* libdrm nouveau_device_open()/close() by bus id: CiukiOS opens the device
 * through the WGL/native front end only (nouveau_device_open_existing). */
#define drmOpen cm_nouveau_drm_open
#define drmClose cm_nouveau_drm_close
#define drmCreateContext cm_nouveau_drm_create_context
#define drmDestroyContext cm_nouveau_drm_destroy_context
void *cm_nouveau_mmap(void *, size_t, int, int, int, uint64_t);
int cm_nouveau_munmap(void *, size_t);
/* The personality itself (CM_NOUVEAU_GLUE) sees the CiukiOS ABI's
 * PROT/MAP numbers instead of the C library's mman declarations. */
#ifndef CM_NOUVEAU_GLUE
#include <sys/mman.h>
#ifndef PROT_READ /* CiukiOS PE CRT headers (sdk/mesa/compat-pe/sys/mman.h) */
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_SHARED 1
#endif
#define mmap(a, s, p, f, fd, o) cm_nouveau_mmap((a), (s), (p), (f), (fd), (uint64_t)(o))
#define munmap(a, s) cm_nouveau_munmap((a), (s))
#endif
#endif

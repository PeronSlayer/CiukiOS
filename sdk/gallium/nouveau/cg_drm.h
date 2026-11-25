/* SPDX-License-Identifier: MIT
 * fx-nv30: the libdrm personality of the CiukiOS Gallium module as the
 * nouveau family uses it (docs/design/f7-family-nvidia-nv30.md section 7,
 * docs/design/gpu-platform-complete.md 7.4). Private to sdk/gallium; not an
 * installed SDK header.
 *
 * A device descriptor names one cm_display. Every Linux DRM ioctl that
 * libdrm (2.4.110 libdrm_nouveau, compiled unchanged) issues on it goes to
 * that display's ioctl callback with its unchanged Linux request number and
 * argument (_IOC_SIZE bytes): on CiukiOS the copied-device adapter
 * (sdk/mesa/device.c) carries it as CIUKI_DRM_CONTROL_REF with the request
 * in `resource` (gpuplat 4.2); a host test answers it directly.
 *
 * Besides the Linux ioctls the personality sends three private requests
 * (type 'C'; DRM's own requests are type 'd', so they never collide):
 *   MAP/UNMAP  mmap/munmap of a GEM object's map_handle (libdrm_macros.h
 *              drm_mmap/drm_munmap from nouveau_bo_map/nouveau_bo_del):
 *              the kernel maps the object into the caller (gpuplat 4.3,
 *              lead decision D2: GTT/system pages mapped, VRAM objects as a
 *              RAM shadow the kernel keeps coherent at CS and CPU_PREP);
 *   PRESENT    show a linear colour buffer object on the display
 *              (gpuplat 4.8: the owner copies it into its scanout region).
 * SEAM(fx-gpuplat round 2/3): these three records are this lane's proposal;
 * the shared personality and the linuxdrm module adopt or replace them. */
#ifndef CG_NOUVEAU_DRM_H
#define CG_NOUVEAU_DRM_H
#include <stddef.h>
#include <stdint.h>
#include "ciuki_mesa.h"

struct cg_drm_map {
    uint64_t offset;  /* in: the GEM object's map_handle (drm_vma offset) */
    uint64_t bytes;   /* in: mapping length */
    uint32_t prot;    /* in: PROT_READ|PROT_WRITE as libdrm asks */
    uint32_t pad;
    uint64_t address; /* out: the mapping in the caller's address space */
};
struct cg_drm_unmap {
    uint64_t address;
    uint64_t bytes;
};
/* A linear colour buffer object (GEM handle) of the caller, width x height
 * pixels of `cpp` bytes, `pitch` bytes apart, starting at `offset`. */
struct cg_drm_present {
    uint32_t handle, offset, pitch, width, height, cpp;
};

#define CG_DRM_REQUEST(dir, nr, type) \
    ((uint32_t)(((dir) << 30) | ((uint32_t)sizeof(type) << 16) | ((uint32_t)'C' << 8) | (nr)))
#define CG_DRM_IOCTL_MAP CG_DRM_REQUEST(3u, 0x01u, struct cg_drm_map)         /* _IOWR('C', 1) */
#define CG_DRM_IOCTL_UNMAP CG_DRM_REQUEST(1u, 0x02u, struct cg_drm_unmap)     /* _IOW('C', 2) */
#define CG_DRM_IOCTL_PRESENT CG_DRM_REQUEST(1u, 0x03u, struct cg_drm_present) /* _IOW('C', 3) */

/* A descriptor naming the display's device, or -errno. The descriptor is a
 * real one (the nouveau winsys dup()s, fstat()s and close()s it:
 * nouveau_drm_winsys.c:73, util/u_hash_table.c:58-90,
 * nouveau_screen.c:379); every duplicate names the same display. */
int cg_drm_open(const struct cm_display *);
/* Forget the display of `fd` (and of its duplicates) and close `fd`. */
void cg_drm_close(int fd);

/* Bound by sdk/gallium/nouveau/platform.h into the libdrm_nouveau units. */
void *cg_drm_mmap(void *, size_t, int, int, int, uint64_t);
int cg_drm_munmap(void *, size_t);
#endif

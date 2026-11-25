/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 2: the one libdrm personality of the CiukiOS Gallium
 * module (docs/design/gpu-platform-complete.md 7.4). Private to
 * sdk/gallium; not an installed SDK header.
 *
 * libdrm.c implements the libdrm 2.4.110 core entry points the Mesa 21.3.9
 * Gallium winsys and the libdrm family libraries call (drmIoctl,
 * drmCommand{None,Read,Write,WriteRead}, drmGetVersion, drmFreeVersion,
 * drmGetCap, drmSetClientCap, drmPrime{HandleToFD,FDToHandle},
 * drmCloseBufferHandle, drmOpen, drmClose, drmMsg) as libdrm's xf86drm.c
 * implements them, over the CiukiOS DRM transport instead of ioctl(2).
 *
 * A device descriptor names one cm_display (a buffer-object device of
 * sdk/mesa/device.c: display->opaque is its cm_device, display->ioctl its
 * CONTROL_REF wire, sdk/gallium/drm_wire.c). The descriptor is a real one:
 * the radeon, nouveau and svga winsys dup() it, fstat() it and close()
 * their duplicate (radeon_drm_winsys.c:832-848, nouveau_drm_winsys.c:52-75,
 * vmw_screen.c:138-153; util/u_hash_table.c:57-90 keys screens by
 * st_dev/st_ino/st_rdev), so every duplicate names the same display.
 *
 * Besides the Linux ioctls the personality sends three private requests
 * of type 'C' (DRM's own are type 'd', so they never collide), as the
 * fx-nv30 lane proposed them (records unchanged):
 *   MAP/UNMAP  mmap/munmap of a GEM object's mmap offset (libdrm_macros.h
 *              drm_mmap/drm_munmap, Mesa's os_mmap/os_munmap on the DRM
 *              descriptor): the kernel maps the object into the caller
 *              (doc 4.3, lead decision D2);
 *   PRESENT    show a linear colour buffer object on the display (doc 4.8:
 *              the owner copies it into its scanout region).
 * The kernel side of the three is round 3 (it needs the page service);
 * until then the kernel answers them as Linux answers an ioctl of a
 * foreign type (drm_ioctl: -ENOTTY), and the records move into abi.h with
 * their kernel implementation. PRESENT's kernel record is in abi.h since
 * fx-svga round 4 (struct ciuki_drm_present, CIUKI_DRM_IOCTL_PRESENT: the
 * kernel adapter routes it to the module owner's present hook with the
 * lease's destination); the private copy below keeps this header free of
 * abi.h (whose S_IF and PROT_ names collide with a host C library's), and
 * tests/host/test_vmwgfx_port.py checks that both are the same record and
 * request number. */
#ifndef CG_DRM_H
#define CG_DRM_H
#include <stddef.h>
#include <stdint.h>
#include "ciuki_mesa.h"

struct cg_drm_map {
    uint64_t offset;  /* in: the GEM object's mmap offset (drm_vma_node_offset_addr) */
    uint64_t bytes;   /* in: mapping length */
    uint32_t prot;    /* in: PROT_READ|PROT_WRITE as the caller asks */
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
/* _IOC_SIZE of a Linux (or the private) request number. */
#define CG_DRM_IOC_SIZE(request) ((uint32_t)(((request) >> 16) & 0x3fffu))

/* A descriptor naming the display's device, or -errno. -EINVAL without an
 * ioctl path (a classic or software display), -EBUSY when the descriptor's
 * file already names another display, -ENOSPC when CG_DRM_DEVICES are
 * open. */
#define CG_DRM_DEVICES 8u
int cg_drm_open(const struct cm_display *);
/* Forget the display of `fd` (and of its duplicates) and close `fd`. */
void cg_drm_close(int fd);
/* The display a descriptor (or a duplicate of it) names; NULL otherwise. */
const struct cm_display *cg_drm_display(int fd);

/* mmap/munmap with the signature of mmap(2): a mapping of a DRM
 * descriptor is a MAP request of its display; anything else (anonymous
 * memory, ordinary files) is the C library's own mmap. Bound in place of
 * mmap/munmap into the upstream units that map buffer objects by
 * drm_platform.h (a forced include, listed in each lane's PATCHES.md). */
void *cg_drm_mmap(void *, size_t, int, int, int, uint64_t);
int cg_drm_munmap(void *, size_t);

/* ioctl with the signature of ioctl(2) (fx-i915): a request on a DRM
 * descriptor takes the display's ioctl path once (no restart; -1 and errno
 * as ioctl(2)), any other descriptor is the C library's ioctl. Bound in
 * place of ioctl into the upstream units that call ioctl(2) on their DRM
 * descriptor by drm_platform_ioctl.h (a forced include, listed in the
 * lane's PATCHES.md). */
int cg_drm_ioctl(int, unsigned long, ...);
#endif

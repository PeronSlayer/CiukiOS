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
 * Round 4: the records and request numbers are abi.h's (ciuki_drm_map,
 * ciuki_drm_unmap, ciuki_drm_present, CIUKI_DRM_IOCTL_MAP/UNMAP/PRESENT;
 * PRESENT's record and number came first with fx-svga round 4 and are the
 * same as this lane's, unified in round 5). The private copies below keep
 * this header free of abi.h (whose S_IF, PROT_ and MAP_ names collide with
 * a host C library's); drm_wire.c (which includes abi.h) asserts they are
 * identical, and tests/host/test_vmwgfx_port.py checks PRESENT's too. The
 * kernel side is the CiukiOS adapter of the shared layer (adapter.c): an
 * owner without client mappings answers MAP EOPNOTSUPP, one without a
 * PRESENT hook answers PRESENT ENOTTY (the client presents with the CPU). */
#ifndef CG_DRM_H
#define CG_DRM_H
#include <stddef.h>
#include <stdint.h>
#include "ciuki_mesa.h"

/* The records of abi.h (ciuki_drm_map, ciuki_drm_unmap,
 * ciuki_drm_present) restated, because abi.h's PROT_* and MAP_* names
 * collide with the C library's <sys/mman.h> in the units that include this
 * header; drm_wire.c (which includes abi.h) asserts both are identical. */
struct cg_drm_map {
    uint64_t offset;  /* in: the GEM object's mmap offset (drm_vma_node_offset_addr) */
    uint64_t bytes;   /* in: mapping length */
    uint32_t prot;    /* in: PROT_READ or PROT_READ|PROT_WRITE */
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
#define CG_DRM_IOCTL_MAP CG_DRM_REQUEST(3u, 0x01u, struct cg_drm_map)         /* _IOWR('C', 1): CIUKI_DRM_IOCTL_MAP */
#define CG_DRM_IOCTL_UNMAP CG_DRM_REQUEST(1u, 0x02u, struct cg_drm_unmap)     /* _IOW('C', 2): CIUKI_DRM_IOCTL_UNMAP */
#define CG_DRM_IOCTL_PRESENT CG_DRM_REQUEST(1u, 0x03u, struct cg_drm_present) /* _IOW('C', 3): CIUKI_DRM_IOCTL_PRESENT */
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
/* Refuse while a screen owns a descriptor; otherwise drain this device's
 * retained mappings before its display callback owner can be freed. A
 * mapping whose UNMAP the kernel refuses EACCES (no client any more) is
 * dropped, not retried; other refusals keep it and fail the retirement. */
int cg_drm_retire(void *opaque);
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

/* fx-gpunv A9: one CIUKI_DRM_WAIT_VBLANK (abi.h ciuki_drm_wait_vblank,
 * Linux drm_wait_vblank_ioctl semantics) through display->wait_vblank:
 * type and sequence in, the reply's count in *count when it answers 0. 0 or
 * the kernel's -errno; -95 (EOPNOTSUPP) without the hook. In drm_wire.c,
 * the unit that includes abi.h. */
int cg_drm_wait_vblank(const struct cm_display *, uint32_t type, uint32_t sequence, uint32_t *count);
#endif

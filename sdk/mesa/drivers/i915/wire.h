/* SPDX-License-Identifier: MIT
 * fx-i915 round 2: the copied control record between the complete Mesa
 * 7.11.2 classic i915 driver (libdrm 2.4.33 libdrm_intel) and the kernel's
 * Linux v6.1.100 i915 module port (src/kernel/drivers/video/intel2d/i915).
 *
 * The record of every libdrm ioctl is the Linux one, unchanged, and the
 * command is the Linux ioctl number itself (DRM_IOCTL_I915_* and the core
 * DRM_IOCTL_GEM_CLOSE/FLINK/OPEN), as docs/design/gpu-platform-complete.md
 * section 4.2 specifies for whole-module ports: the kernel copies the
 * argument once (_IOC_SIZE bytes) and copies the table's out bytes back; the
 * user pointers inside an argument (execbuffer object and relocation
 * arrays, pwrite/pread data) are read and written by the port itself at the
 * upstream copy_from_user/copy_to_user sites. In a 32-bit address space the
 * encoder sends a CIUKI_DRM_CONTROL_REF naming the argument (wire.c); a
 * 64-bit host model passes the request in process.
 *
 * CM_I915_PRESENT is the one request that is not an i915 ioctl: the X
 * server's DRI2SwapBuffers, the kernel copies the client's back buffer to its
 * leased scanout. Round 4: it is the shared adapter's private PRESENT request
 * of every whole Linux module (src/kernel/include/ciuki/abi.h
 * CIUKI_DRM_IOCTL_PRESENT, _IOW('C', 3, struct ciuki_drm_present), served by
 * the family owner's present_bo hook, linuxdrm/adapter.c); this header keeps
 * a private copy (as sdk/gallium/cg_drm.h does) that
 * tests/host/test_i915_port.py checks against abi.h. It replaces round 2's
 * private CM_I915_SWAP (0xa0) of the retired intel2d DRM driver. */
#ifndef CM_I915_WIRE_H
#define CM_I915_WIRE_H
#include <stdint.h>
#define CM_I915_DRIVER_ID 15u     /* next free private id after nouveau (10); 11-14 are Gallium families */
#define CM_I915_PRESENT 0x40184303u /* struct cm_i915_present (CIUKI_DRM_IOCTL_PRESENT) */
#define CM_I915_ARGUMENT_MAX 4096u /* CIUKI_DRM_IOCTL_ARGUMENT_MAX */
/* Round 8: the adapter's MAP and UNMAP requests (abi.h CIUKI_DRM_IOCTL_MAP,
 * _IOWR('C', 1, struct ciuki_drm_map), and CIUKI_DRM_IOCTL_UNMAP, _IOW('C',
 * 2, struct ciuki_drm_unmap); tests/host/test_i915_port.py checks these
 * copies): libdrm's mmap(2) and munmap(2) of an object's GTT mmap offset
 * (drm_intel_gem_bo_map_gtt, Linux v6.1.100 gem/i915_gem_mman.c). Round 7's
 * GTT_COPY ('C' 4) is gone. */
#define CM_I915_MAP 0xC0204301u
#define CM_I915_UNMAP 0x40104302u
struct cm_i915_request {
    uint32_t command;              /* the Linux ioctl number, or CM_I915_PRESENT/MAP/UNMAP */
    uint32_t bytes;                /* _IOC_SIZE(command) */
    void *argument;                /* the caller's record */
};
struct cm_i915_present {
    uint32_t handle;               /* the back buffer, a GEM handle of the client */
    uint32_t offset;               /* first byte of the frame in the object */
    uint32_t pitch, width, height, cpp;
};
#pragma pack(push, 4)
struct cm_i915_map {
    uint64_t offset;               /* in: the object's mmap offset (GEM_MMAP_GTT) */
    uint64_t bytes;                /* in: the length (page-rounded by the kernel) */
    uint32_t prot;                 /* in: PROT_READ (1) or PROT_READ | PROT_WRITE (3) */
    uint32_t pad;
    uint64_t address;              /* out: the mapping's user address */
};
struct cm_i915_unmap {
    uint64_t address;
    uint64_t bytes;
};
#pragma pack(pop)
#endif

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
 * CM_I915_SWAP is the one private command: the X server's DRI2SwapBuffers,
 * the kernel copies the client's back buffer to its leased scanout. */
#ifndef CM_I915_WIRE_H
#define CM_I915_WIRE_H
#include <stdint.h>
#define CM_I915_DRIVER_ID 15u     /* next free private id after nouveau (10); 11-14 are Gallium families */
#define CM_I915_SWAP 0xa0u        /* struct cm_i915_swap */
#define CM_I915_ARGUMENT_MAX 4096u /* CIUKI_DRM_IOCTL_ARGUMENT_MAX */
struct cm_i915_request {
    uint32_t command;              /* the Linux ioctl number, or CM_I915_SWAP */
    uint32_t bytes;                /* _IOC_SIZE(command) */
    void *argument;                /* the caller's record */
};
struct cm_i915_swap {
    uint32_t handle;               /* the back buffer, a GEM handle of the client */
    uint32_t pitch, width, height, cpp, reserved;
};
#endif

/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 2: the intel2d owner's DRM driver for the Linux v6.1.100
 * i915 port (i915/i915_port.h), DRM driver id 15 of the shared dispatcher
 * (sdk/mesa/drivers/i915/wire.h CM_I915_DRIVER_ID; 11-14 are reserved for
 * the Gallium families, docs/design/gpu-platform-complete.md 7.3).
 *
 * OPEN hands the render engine over (the owner's begin: intel2d/engine.c
 * intel_engine_handover, the window lease and the scanout), runs the
 * upstream probe (i915_port_create) and opens one DRM file for the client;
 * CONTROL_REF carries one Linux i915/core ioctl per request with drm_ioctl
 * semantics (the argument copied once, the table's out bytes copied back,
 * user pointers read and written through the caller's copy routines);
 * the one private command INTEL_I915_SWAP is the X server's
 * DRI2SwapBuffers: the client's back buffer is read (GEM PREAD, which
 * waits for its rendering) into the leased scanout; CLOSE closes the file,
 * proves the GT idle and tears the port down (i915_port_destroy), and the
 * owner's end takes the engine back (intel_engine_takeback). A failed
 * destroy keeps the port and the client (retried at the next close); a
 * fault quarantines the service.
 *
 * The owner's platform side (the i915_port_io services over the kernel's
 * MMIO, PCI and GTT accessors, the window reservation, the presenter
 * sections and the render3d backend's admission after a hardware probe) is
 * port-plan item P3 (docs/design/f7-family-intel-gen2-gen3.md section 13);
 * no backend registers this driver yet. */
#ifndef CIUKI_INTEL_I915_DRM_H
#define CIUKI_INTEL_I915_DRM_H
#include <stdint.h>
#include "i915/i915_port.h"
#define INTEL_I915_DRIVER_ID 15u  /* sdk/mesa/drivers/i915/wire.h CM_I915_DRIVER_ID */
#define INTEL_I915_SWAP 0xa0u     /* CM_I915_SWAP */
/* The record of INTEL_I915_SWAP (wire.h struct cm_i915_swap). */
struct intel_i915_swap {
    uint32_t handle;              /* the back buffer: a GEM handle of the client */
    uint32_t pitch, width, height, cpp, reserved;
};
/* The leased scanout: the owner's CPU mapping of the visible surface. */
struct intel_i915_scanout {
    uint8_t *cpu;
    uint32_t pitch, width, height, cpp;
};
struct intel_i915_owner {
    const struct i915_port_io *io;
    void *ctx;
    uint32_t generation;
    uint16_t pci_device;
    int ready;
    /* Hands the engine over and fills the port's configuration (the
     * lease: BARs, window, pages, the HWS_PGA/HWSTAM values to put back)
     * and the scanout. A failure leaves the 2D owner running. */
    int (*begin)(void *, struct i915_port_config *, struct intel_i915_scanout *);
    /* lost = 0 after i915_port_destroy returned 0 or after a failed
     * i915_port_create (which put everything back before returning): takes
     * the engine back. lost = 1 after a faulted or stranded port (destroy
     * -EIO/-EBUSY/-ENODEV): the engine state is unproven, the owner stays
     * stopped. Nonzero quarantines. */
    int (*end)(void *, int lost);
    /* One presenter section around every operation that reaches the
     * engine (as nv2d's mesalock); NULL where the caller serialises. */
    int (*enter)(void *);
    void (*leave)(void *);
};
extern const struct drm_driver intel_i915_drm_driver;
/* The port's counters for an open client (the hardware probe's record and
 * the host fixtures): -ENODEV when the client has no port. */
int intel_i915_drm_stats(const void *client, struct i915_port_stats *out);
#endif

/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 3 (port plan P3; round 4 on the shared Linux DRM layer): the
 * intel2d owner's view for the platform of the Linux v6.1.100 i915 module
 * (i915_platform.c). driver.c implements
 * these over its own leases (register BAR, GTT, configuration space); the
 * platform never maps or claims anything of the device itself. */
#ifndef CIUKI_INTEL2D_I915_PLATFORM_H
#define CIUKI_INTEL2D_I915_PLATFORM_H
#include <stdint.h>
#include <stdbool.h>
#include <ciuki/fbdev.h>
#include "intel2d.h"
struct intel2d_i915_view {
    struct intel_engine *engine;
    struct fb_device fb;
    uint16_t device, bridge_device, subsystem_vendor, subsystem_device;
    uint8_t revision;
    uint32_t mmio_bus, aperture_bus, aperture_bytes;
    /* fx-i915 round 5, gen3: the GTTADR BAR and the chipset flush page this
     * owner leases (firmware's or the bus page it enabled); 0 on gen2. */
    uint32_t gtt_bus, ifp_bus;
    bool gen3;
    /* fx-i915 round 9 (port plan P4): the firmware's graphics stolen memory
     * this owner decoded (stolen_valid, the early-quirks.c rule) and the
     * pipe plane A scans out on (DSPACNTR bit 24); the plane itself is
     * scanout_valid's: enabled, linear, base 0 (DSPAADDR), pitch fb.pitch. */
    uint32_t stolen_bus, stolen_bytes, plane_pipe;
    uint32_t irq;
};
/* -ENODEV unless an engine of this owner is active (or handed): gen2 and
 * (round 5) gen3. */
int intel2d_i915_view(struct intel2d_i915_view *);
/* The register lease (MMADR + [0, 0x10000), reads also of the display
 * registers [0x70000, 0x72000)); UINT32_MAX / refused outside it. */
bool intel2d_i915_mmio_ok(uint32_t offset, unsigned bytes, bool write);
uint32_t intel2d_i915_mmio_read(uint32_t offset, unsigned bytes);
void intel2d_i915_mmio_write(uint32_t offset, uint32_t value, unsigned bytes);
/* GTT entries of the aperture (gen2: MMADR + 0x10000; gen3: GTTADR). */
uint32_t intel2d_i915_pte_read(unsigned index);
void intel2d_i915_pte_write(unsigned index, uint32_t pte);
unsigned intel2d_i915_pte_count(void);
/* Configuration reads: function 0 = the GPU, 1 = the host bridge. */
int intel2d_i915_config_read(unsigned function, unsigned where, uint32_t *value, unsigned bytes);
void intel2d_i915_clflush(void *address, unsigned long bytes);
/* Gen3 (round 5): a write of the leased chipset flush page, and the
 * configuration writes admitted for the module (the bridge's I915_IFPADDR
 * with the leased page enabled, the GPU's I915_GDRST byte 0 or 1); -EPERM
 * otherwise and on gen2. */
void intel2d_i915_ifp_write(uint32_t offset, uint32_t value);
int intel2d_i915_config_write(unsigned function, unsigned where, uint32_t value, unsigned bytes);
void intel2d_i915_wbinvd(void);
/* fx-i915 round 8: a write-combined kernel view of bytes [offset, offset +
 * bytes) of the aperture (vmm_ioremap), NULL when refused; the platform
 * asks only for the leased window. Thread context. */
const void *intel2d_i915_aperture_map(uint32_t offset, uint32_t bytes);
void intel2d_i915_aperture_unmap(const void *view, uint32_t bytes);
bool intel2d_i915_live(void);
uint64_t intel2d_i915_now_us(void);
/* The hand-over (inside the caller's presenter 3D section) and the
 * take-back (takes the presenter itself, as the boot activation). */
int intel2d_i915_handover(struct intel_handover *);
int intel2d_i915_takeback(void);
/* fx-intelops round 2 addendum: the take-back inside the owner's stop
 * (under the presenter, which it does not take): the engine stays stopped. */
int intel2d_i915_release(void);
void intel2d_i915_quarantine(const char *why);
int intel2d_i915_display_lease(bool acquire);
int intel2d_i915_firmware_ports(bool release);
uint8_t intel2d_i915_port_read(uint16_t);
void intel2d_i915_port_write(uint16_t, uint8_t);
void intel2d_i915_revoke(void);
int intel_i915_bind(struct vfs *, const struct pci_func *) __attribute__((weak));
int intel_i915_shutdown(void) __attribute__((weak));
/* fx-intelops round 2 addendum: the owner's stop (driver.c runtime_stop,
 * under the presenter) while the port holds the engine for a render client
 * without the KMS provider: 0 once the client is closed and the module
 * unloaded (the engine back, stopped); -EBUSY while a request is at work
 * (the mode change retries). */
int intel_i915_owner_stop(void) __attribute__((weak));
struct xddx_services;
struct linuxdrm_file_mapper;
/* Borrow the persistent provider for the unified DDX. NULL selects the real
 * kernel lazy BO mapper; a supplied transport must implement the same
 * fault/revocation contract. Calls using kernel aliases run through
 * ddx_call's guarded display/DRM scope. Shutdown refuses retained files/VMAs. */
int intel_i915_ddx_services(struct xddx_services *, const struct linuxdrm_file_mapper *);
int intel_i915_ddx_call(int (*fn)(void *), void *);
/* i915_platform.c: functional bring-up (ordinary desktop/first OPEN and
 * display_driver.qualify_3d). QUERY never starts a probe. */
int intel_i915_probe(uint32_t generation) __attribute__((weak));
void intel_i915_desktop_presented(uint32_t generation) __attribute__((weak));
/* Round 11: the gen2/gen3 providers' unbind_ready (display_driver.h): 0, or
 * -EBUSY while the probe worker runs or the X front's view is still mapped. */
int intel_i915_unbind_ready(void) __attribute__((weak));
/* Round 4: the bound module's counters (the probe record, host fixtures):
 * -ENODEV while no module is bound. */
struct i915_port_stats;
int intel_i915_stats(struct i915_port_stats *out);
#endif

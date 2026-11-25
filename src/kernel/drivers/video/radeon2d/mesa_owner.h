/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gap61 (G5): the existing Radeon owner's interface to the Linux v4.4
 * DRI1 radeon port (mesa/radeon_mesa.h). No PCI claim, client mapping or
 * interrupt; the owner's MMIO, heap mapping and quarantine stay
 * authoritative. */
#ifndef CIUKI_RADEON_MESA_OWNER_H
#define CIUKI_RADEON_MESA_OWNER_H
#include <stdint.h>
#include <stdbool.h>
#include "mesa/radeon_mesa.h"
#define RADEON_MESA_DRIVER_ID 7u /* sdk/mesa/drivers/radeon/wire.h CM_RADEON_DRIVER_ID */
/* Client addressing limit of the shared device adapter (sdk/mesa/device.c). */
#define RADEON_MESA_VRAM_LIMIT (32u * 1024u * 1024u)
struct render3d_service;
struct render3d_host;
struct dri1_wait_vblank;
struct fb_device;
struct radeon_mesa_owner {
    /* submit/idle/gart_write/memory of the qualified owner; ctx is its own. */
    struct radeon_mesa_host transport;
    struct radeon_mesa_chip chip;
    uint32_t generation;
    int ready;
    /* Starts the original CP lifecycle (PCI GART, microcode, ring), clears
     * the client's heap with CPU stores and writes the guard pages. A
     * failure leaves no submitted work and no running CP behind. */
    int (*initialize)(void *, const struct radeon_mesa_config *);
    int (*guards)(void *, const struct radeon_mesa_config *);
    /* Original teardown; on failure all DMA/GART backing stays pinned. */
    int (*release)(void *);
    /* mesalock: one fbdev presenter 3D section (fbdev_render3d_enter) around
     * every DRM operation that reaches the CP, the PCI GART or the 2D
     * registers (saved_2d), as the Savage and tdfx owners bracket theirs: the
     * desktop's 2D requests, cursor, LeaveVT and the DOS mode provider use
     * them under the presenter. A refusal touched nothing. NULL only in
     * fixtures whose caller already serialises. */
    int (*enter)(void *);
    void (*leave)(void *);
    /* fx-legacydrm: the module's installed interrupt line after initialize
     * (0: none; GETPARAM IRQ_NR), and drm_wait_vblank_ioctl on it (optional;
     * no presenter section: GEN_INT_CNTL/STATUS and CRTC_CRNT_FRAME belong to
     * the module's interrupt path, not to the 2D state mesalock restores). */
    uint32_t irq;
    int (*wait_vblank)(void *, struct dri1_wait_vblank *);
};
extern const struct drm_driver radeon_mesa_drm_driver;
int radeon_mesa_owner_prepare(uint32_t) __attribute__((weak));
int radeon_mesa_owner_reserve(void *) __attribute__((weak));
void radeon_mesa_owner_unreserve(void *) __attribute__((weak));
int radeon_mesa_owner_stop(void) __attribute__((weak));
/* fx-legacydrm round 3 (lead decision 6): suspend (false) / resume (true)
 * with the DRM client kept open; 0 without a client. The display owner's
 * power path calls it with the presenter held (mesa-drm-port.md L.7.3). */
int radeon_mesa_owner_power(bool) __attribute__((weak));
void radeon_mesa_owner_lost(void *) __attribute__((weak));
#endif

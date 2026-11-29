/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5) Mach64: private owner interface between the shared DRM
 * dispatcher client (mesa_owner.c) and the existing Mach64 2D owner
 * (mesa_platform.c). No PCI/MMIO claim and no client mapping here. */
#ifndef CIUKI_MACH64_MESA_DRM_H
#define CIUKI_MACH64_MESA_DRM_H
#include <stdint.h>
#include <stdbool.h>
#include "mesa/mach64_mesa.h"
#define MACH64_MESA_DRIVER_ID 8u
/* Charged to the render3d RAM ceiling: one module instance (mesa/port.c
 * mach64_mesa_resident_bytes, host-tested to fit) and the client record. */
#define MACH64_MESA_RESIDENT_BYTES (256u*1024u)
/* Installed only by the existing display owner. initialize proves idle,
 * clears the client's extents with CPU stores and writes full-page guards;
 * guards verifies them after idle; present copies the private front buffer
 * to the visible scanout (the only path to it); idle is the 2D owner's idle
 * proof. read/write/delay/memory/restore/log back the module instance
 * (mach64_mesa_host). */
struct fb_device;
struct render3d_window;
struct dri1_wait_vblank;
struct mach64_mesa_owner {
    void *ctx;
    uint32_t chipset, generation;
    int ready;
    uint32_t (*read)(void *, unsigned);
    int (*write)(void *, unsigned, uint32_t);
    void (*delay)(void *, unsigned);
    int (*memory)(void *, uint32_t, void *, uint32_t, int);
    int (*restore)(void *);
    void (*log)(void *, const char *);
    int (*idle)(void *);
    int (*initialize)(void *, const struct mach64_mesa_config *);
    int (*guards)(void *, const struct mach64_mesa_config *);
    int (*present)(void *, const struct mach64_mesa_config *, const struct fb_device *);
    void (*lost)(void *, const char *, int);
    /* fx-gpuhist round 24, optional: the windowed swap, the plane at
     * `offset` (the config's front or back) copied into the window's
     * visible boxes (render3d.h render3d_window, screen pixels, the window's
     * client area at w->x,w->y). Absent: the family presents no window. */
    int (*present_window)(void *, const struct mach64_mesa_config *, const struct fb_device *, uint32_t,
                          const struct render3d_window *);
    /* mesalock: one fbdev presenter 3D section (fbdev_render3d_enter) around
     * every DRM operation that reaches the engine (the module's pseudo-DMA
     * register stream, its idle proofs, the CPU heap copies and the 2D
     * context restore), as the Savage and tdfx owners bracket theirs: the
     * desktop's 2D requests, cursor, LeaveVT and the DOS mode provider use the
     * same GUI registers under the presenter. A refusal touched nothing.
     * NULL only in fixtures whose caller already serialises. */
    int (*enter)(void *);
    void (*leave)(void *);
    /* fx-legacydrm (docs/design/mesa-drm-port.md L.6): initialize installs
     * the device's interrupt (the original mach64_irq.c on the shared DRI1
     * core) as the DDX's ATIDRIIrqInit follows ATIDRIKernelInit; release
     * (optional) runs after the client's DRM_MACH64_CLEANUP_DMA or a failed
     * open and uninstalls it (drmCtlUninstHandler); irq is the installed
     * line (0: irq-free) the client reports for MACH64_PARAM_IRQ_NR;
     * wait_vblank (optional) is DRM_IOCTL_WAIT_VBLANK on it. */
    void (*release)(void *);
    int (*wait_vblank)(void *, struct dri1_wait_vblank *);
    uint32_t irq;
    /* fx-legacydrm round 6 (docs/design/mesa-drm-port.md L.12.4), optional,
     * all or none: bus-master DMA. dma_alloc/dma_free back the instance's
     * descriptor ring, DMA buffers and DMA-test page (mach64_mesa_host);
     * master is the PCI command register's bus-master bit (pci_set_master at
     * the DRM's load), on before a bus-master instance is created and off
     * after its destroy or its fallback to pseudo-DMA. The retained claim
     * of L.8.1, inside the client's section: retain hands the platform the
     * instance whose bus master runs after this request (the section then
     * parks instead of leaving; NULL: none, it leaves), drop ends such a run
     * (mach64_mesa_release, a failure is the owner's loss) before any path
     * that uses the engine or the heap itself, and poll is the display
     * worker's drm_driver.poll (the hold, a pending mode change). */
    void *(*dma_alloc)(void *, uint32_t, uint32_t, uint32_t *);
    void (*dma_free)(void *, void *, uint32_t, uint32_t);
    int (*master)(void *, int);
    void (*retain)(void *, struct mach64_mesa *);
    int (*drop)(void *);
    int (*poll)(void *);
};
struct mach64_mesa_device {
    struct mach64_mesa_owner *owner;
    uint32_t heap_first, heap_bytes;
};
/* Plans the private layout of one client inside [first, end) (the
 * xf86-video-mach64 6.9.6 atimach64exa.c DRI order: front, back, 16-bit
 * depth, then the local texture heap rounded to its granularity), with a
 * 4 KiB guard page around every extent. */
int mach64_mesa_layout(uint32_t chipset, uint32_t first, uint32_t end, uint32_t width, uint32_t height,
                       uint32_t color_bits, struct mach64_mesa_config *);
struct drm_driver;
extern const struct drm_driver mach64_mesa_drm_driver;
struct render3d_backend;
const struct render3d_backend *mach64_mesa_backend(void);
#endif

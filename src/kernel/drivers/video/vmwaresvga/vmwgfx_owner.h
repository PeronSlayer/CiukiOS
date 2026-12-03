/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 4: the SVGA II 3D owner on the complete upstream stack
 * (docs/design/f7-family-vmware-svga3d.md S3, S14.7, S15): the render3d
 * backend whose DRM driver is the shared layer's adapter
 * (linuxdrm_ciuki_driver), the vmwgfx module bound around the DDX's FIFO
 * lend/reclaim, and the module side of the client's PRESENT request.
 *
 *   start (driver.c)        vmw_port_preflight, read-only, once per boot;
 *                           vmsvga_gallium_configure with its answer: the
 *                           backend is the family's only when the module
 *                           would load and the device has SVGA3D (stock
 *                           QEMU: no_pitchlock, nothing changes)
 *   render3d attach         the service, registered with the adapter
 *                           (device NULL: QUERY plans layouts, nothing bound)
 *   first client's OPEN     render3d reserve: host->begin (the DDX lends the
 *                           FIFO, the VRAM beyond the scanout is claimed and
 *                           mapped write-combined), linuxdrm_kernel_init,
 *                           vmw_port_create (linuxdrm_bind of vmwgfx), the
 *                           adapter's device; a refused create gives the
 *                           device back (host->end: vmsvga_ddx_reclaim) and
 *                           closes the family's admission for this start
 *   CIUKI_DRM_IOCTL_PRESENT vmw_port_present at the lease's origin (0,0),
 *                           at most the lease's width x height; a window
 *                           drawable's client: recorded by the adapter
 *   PRESENT_WINDOW          (fx-gpuhist round 24) vmw_port_present_rects of
 *                           the recorded object into the window's boxes
 *   last client's CLOSE     render3d unreserve: vmw_port_destroy
 *                           (linuxdrm_unbind), host->end
 *   2D owner's stop         vmsvga_gallium_stop before vmsvga_ddx_stop:
 *                           render3d_close of the service (the client's
 *                           close, unreserve, detach)
 *   lost module             (a BUG or a hung wait quarantined the layer, a
 *                           destroy or reclaim refused) the device stays
 *                           the module's: the 2D owner is quarantined
 *                           (host->lost), 3D is off for the boot and the
 *                           display falls back as for any owner fault
 *
 * One display owner: the module touches the device only between begin and
 * end, while the DDX holds no FIFO window (VMSVGA_DDX_FIFO_3D) and the f7-31
 * transport is not offered (one 3D owner per device). */
#ifndef CIUKI_VMWARESVGA_VMWGFX_OWNER_H
#define CIUKI_VMWARESVGA_VMWGFX_OWNER_H
#include <stdbool.h>
#include <stdint.h>
#include "vmwgfx/vmw_port.h"
struct fb_device;

/* CG_FAMILY_SVGA of sdk/gallium/ciuki_gallium.h (ciuki_drm_info.driver). */
#define VMSVGA_GALLIUM_FAMILY 13u

struct render3d_backend;
struct vmsvga_gallium_host {
    void *ctx;
    /* Before vmw_port_create: the FIFO lent to the 3D owner and cfg->vram
     * set to a CPU mapping of the whole of VRAM (cfg->vram_bytes). 0 or
     * -errno, nothing held on failure. */
    int (*begin)(void *ctx, struct vmw_port_config *cfg);
    /* After vmw_port_destroy or a refused create: the mapping revoked, the
     * VRAM claim released, the FIFO reclaimed by the DDX. 0 or -errno. */
    int (*end)(void *ctx);
    /* The module keeps the device (lost): quarantine the 2D owner. */
    void (*lost)(void *ctx, const char *why);
    struct vmw_port_io io;
    struct vmw_port_config cfg;
    /* The scanout the owner serves (its framebuffer generation). */
    uint32_t generation, width, height, bpp;
    /* fx-gpuhist round 26 (optional): the screen the owner serves, with its linear scanout mapping, for the CPU
     * conversion of a lease's PRESENT on a desktop of the other 16-bit layout (vmwgfx_owner.c convert_frame). NULL
     * (or a NULL answer): such a PRESENT is blitted by the device unconverted (a window's present never needs it:
     * the kernel passes its screen). */
    const struct fb_device *(*screen)(void *ctx);
};

/* After the preflight of a start: preflight is vmw_port_preflight's answer
 * (0: the module would load on an SVGA3D device). Replaces the previous
 * start's record; a module lost earlier keeps 3D off for the boot. */
void vmsvga_gallium_configure(const struct vmsvga_gallium_host *, int preflight, const struct vmw_port_caps *);
/* The 2D owner stopped (after vmsvga_gallium_stop succeeded). */
void vmsvga_gallium_forget(void);
/* The family's backend is this one (configured, not refused, not lost). */
bool vmsvga_gallium_selected(void);
const struct render3d_backend *vmsvga_gallium_backend(void);
/* The module holds the device (between begin and end). */
bool vmsvga_gallium_live(void);
/* Before the 2D owner's stop: the service closed (its client, the module,
 * the device given back). 0, -EBUSY (transient: a client transaction runs),
 * or -EIO (the module keeps the device). */
int vmsvga_gallium_stop(void);

struct vmsvga_gallium_stats {
    bool configured, selected, live, lost;
    int preflight, last_error;
    const char *reason, *refusal;
    uint32_t attaches, creates, create_failures, destroys, presents, present_failures, layouts;
    uint32_t window_presents;   /* fx-gpuhist round 24: PRESENT_WINDOW copies */
};
void vmsvga_gallium_get_stats(struct vmsvga_gallium_stats *);
#endif

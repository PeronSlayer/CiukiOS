/* CiukiOS display events on the X.Org VMware DDX port (xf86-video-vmware
 * 13.4.0, legacy path; fx-svga round 3). SPDX-License-Identifier: GPL-2.0-only
 *
 * No register programming lives here or in driver.c: the SVGA II mode,
 * FIFO set-up, cursor and VGA state are programmed only by
 * third_party/xf86-video-vmware-13.4.0 through its port interface
 * (ciuki/vmware_port.h). Design: docs/design/f7-family-vmware-svga3d.md S3
 * and S9 (fx-svga round 3, build/codex/svga-r3-ddx.md until merged).
 *
 *   driver start (shell screen)   vmware_port_attach at the firmware's
 *                                 geometry: PreInit + ScreenInit (or EnterVT
 *                                 of the screen left before), the frame kept
 *                                 (PATCHES.md item 6), VMWAREModeInit writes
 *                                 the same size/bpp; then the FIFO is lent
 *                                 to the presenter (vmware_port_fifo_release:
 *                                 drained, VMWAREStopFIFO)
 *   presenter drawing (CPU)       nothing: with the FIFO disabled the device
 *                                 runs framebuffer traces (svga_reg.h:1059-
 *                                 1063, QEMU v11 vmware_vga.c:1142-1146), so
 *                                 every CPU write of the presenter reaches the
 *                                 host's screen without a rectangle report
 *   fills and copies              none: 13.4.0's legacy path has no 2D
 *                                 acceleration (XAA was dropped); the
 *                                 presenter's software renderer writes them
 *   cursor image                  one FIFO window: vmware_port_fifo_reclaim
 *                                 (VMWAREInitFIFO), SVGA_CMD_DEFINE_CURSOR
 *                                 (vmwareLoadCursorImage/SetCursorColors),
 *                                 vmware_port_fifo_release (drain proof,
 *                                 VMWAREStopFIFO); then fifo_returned lets the
 *                                 other synchronous FIFO user re-base
 *   cursor position/visibility    cursor registers only (vmwarecurs.c:194-262,
 *                                 PATCHES.md item 11), FIFO stays lent
 *   damage window                 vmware_port_damage_begin/_end
 *                                 (VMWAREPre/PostDirtyBBUpdate:
 *                                 SVGA_CMD_UPDATE) inside a FIFO window
 *   driver stop, DOS, mode change vmware_port_fifo_reclaim, vmware_port_leave
 *                                 (VMWARELeaveVT -> VMWARERestore: the saved
 *                                 SVGA and VGA registers, FIFO disabled as
 *                                 the firmware had it)
 *   3D owner (design S3)          vmsvga_ddx_lend / vmsvga_ddx_reclaim around
 *                                 vmw_port_create / vmw_port_destroy */
#ifndef CIUKI_VMWARESVGA_DDX_H
#define CIUKI_VMWARESVGA_DDX_H
#include <ciuki/accel.h>
#include "../../../../../third_party/xf86-video-vmware-13.4.0/ciuki/vmware_port.h"

/* First-fit allocator over a fixed buffer (the mach64/tdfx ports' arena):
 * the X server records the driver allocates (ScrnInfoRec, VMWARERec with its
 * cursor pixmaps, vgaHW save areas, the mode pool) exceed the kernel heap's
 * request limit. 256 KiB; the host test records the peak. */
#define VMSVGA_DDX_ARENA_BYTES (256u * 1024u)
struct vmsvga_ddx_arena {
    uint8_t *bytes;   /* NORMAL pages while the port has live blocks, never image .bss */
    bool ready;
    uint32_t in_use, peak, refused;
    uint32_t backings, releases;
};
void *vmsvga_ddx_arena_alloc(struct vmsvga_ddx_arena *, size_t);
void vmsvga_ddx_arena_free(struct vmsvga_ddx_arena *, void *);
int vmsvga_ddx_arena_reserve(struct vmsvga_ddx_arena *);
void vmsvga_ddx_arena_trim(struct vmsvga_ddx_arena *);

/* Who may write the FIFO now. */
enum vmsvga_ddx_fifo {
    VMSVGA_DDX_FIFO_DRIVER = 0, /* the DDX configured it (inside a window, or a failed release) */
    VMSVGA_DDX_FIFO_PRESENTER,  /* lent, disabled: framebuffer traces present the CPU's writes */
    VMSVGA_DDX_FIFO_3D,         /* lent to the 3D owner (vmw_port_create .. vmw_port_destroy) */
};

/* What the owner did, for the measurement and the boot record. resynced:
 * releases whose FIFO the first legacy sync left not empty (PATCHES.md
 * item 12). */
struct vmsvga_ddx_cost {
    uint32_t windows, window_failures, cursor_images, updates, moves, shows;
    uint32_t lends, reclaims, resynced;
};

/* fx-vmsvga: the first port call since the last start that failed with an
 * error that reaches the device (not -EOPNOTSUPP, -EINVAL or -EBUSY), so the
 * owner's record names the failing operation, the port's latched fault and
 * the FIFO registers of the last release. */
struct vmsvga_ddx_failure {
    const char *op;            /* NULL: none since start; else "fifo_reclaim", "fifo_release",
                                * "cursor_colors", "cursor_image", "cursor_move", "cursor_show",
                                * "damage", "update_all", "attach", "leave" */
    const char *fault;         /* vmware_port_fault after the call (NULL: none latched) */
    int error;                 /* the port's negative errno */
    uint32_t count;            /* such failures since start */
    struct vmware_drain drain; /* the last vmware_port_fifo_release's drain at that moment */
};

struct vmsvga_ddx {
    const struct xddx_services *services;
    struct xddx *port;
    struct xddx_pci pci;
    struct xddx_layout layout;
    struct xddx_mode mode;
    struct fb_device fb;
    enum vmsvga_ddx_fifo fifo;
    bool screen, shape, visible;
    int32_t x, y;
    uint32_t fg, bg;          /* native pixels of the defined cursor */
    const char *reason;
    /* After every FIFO window the DDX closed (FIFO drained and disabled
     * again, its MIN/MAX/NEXT_CMD/STOP rewritten by VMWAREInitFIFO): the
     * other synchronous FIFO user (the f7-31 transport, engine.c) re-bases.
     * 0 or a negative errno; an error is reported by the operation. */
    int (*fifo_returned)(void *);
    void *fifo_ctx;
    struct vmsvga_ddx_cost cost;
    struct vmsvga_ddx_failure failure; /* cleared by vmsvga_ddx_start */
    struct vmware_drain resync;        /* the last release that needed more than one sync */
    uint8_t source[512], mask[512];
};
/* The SVGA II id of upstream VMwareDeviceMatch the kernel driver owns
 * (15ad:0405; 15ad:0710 is SVGA (I), not nominated). */
bool vmsvga_ddx_device(uint16_t vendor, uint16_t device);
/* Read-only: the X screen configuration of a firmware framebuffer, or false
 * (depth/bpp the driver does not run, a mode below the attached screen's
 * 800x600 minimum, VMWAREPreInit's default mode). */
bool vmsvga_ddx_describe(const struct fb_device *, uint32_t vram_bytes, struct xddx_layout *, struct xddx_mode *);
int vmsvga_ddx_start(struct vmsvga_ddx *, const struct xddx_pci *, const struct fb_device *, uint32_t vram_bytes);
int vmsvga_ddx_stop(struct vmsvga_ddx *);
void vmsvga_ddx_close(struct vmsvga_ddx *);
/* The presenter may write the frame: the FIFO is lent to it. Cached. */
bool vmsvga_ddx_cpu_ready(const struct vmsvga_ddx *);
/* bit 1: hardware cursor (never bit 0: no 2D acceleration in 13.4.0). */
unsigned vmsvga_ddx_capabilities(const struct vmsvga_ddx *);
int vmsvga_ddx_cursor_set(struct vmsvga_ddx *, const struct accel_cursor *);
int vmsvga_ddx_cursor_move(struct vmsvga_ddx *, int32_t, int32_t);
int vmsvga_ddx_cursor_show(struct vmsvga_ddx *, bool);
/* -EOPNOTSUPP: the legacy path registers no DPMS function (vmware.c). */
int vmsvga_ddx_dpms(struct vmsvga_ddx *, int mode);
/* SVGA_CMD_UPDATE of a rectangle (NULL: the whole screen) in one FIFO
 * window, for a host that must re-read the frame (after the 3D owner). */
int vmsvga_ddx_update(struct vmsvga_ddx *, const struct fb_rect *);
/* Design S3: the FIFO to the 3D owner (cursor hidden, the FIFO already
 * drained and disabled) and back (VMWAREInitFIFO, cursor redefined, a full
 * update, lent to the presenter again). Cursor calls answer -EBUSY between. */
int vmsvga_ddx_lend(struct vmsvga_ddx *);
int vmsvga_ddx_reclaim(struct vmsvga_ddx *);
#endif

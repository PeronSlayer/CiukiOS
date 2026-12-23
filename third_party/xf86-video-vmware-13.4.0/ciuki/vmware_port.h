/* CiukiOS port boundary of the X.Org VMware DDX, legacy path
 * (xf86-video-vmware 13.4.0). Private kernel interface, not a userspace or
 * SDK ABI. SPDX-License-Identifier: MIT
 *
 * Everything that programs the device is the upstream driver under
 * ../upstream/src (vmware.c through its generated view gen/vmware.c,
 * ../PATCHES.md) and the unmodified X server vgaHW module of
 * third_party/xorg-server-headers. The X server's role around the driver is
 * the shared xddx layer (src/kernel/drivers/video/xddx, xddx_port.h); this
 * file adds what is specific to the vmware driver: its descriptor, its
 * limits, the attached (kept) firmware frame, damage presentation, the FIFO
 * hand-over to the vmwgfx kernel port and its state report. The
 * vmware_port_* names are this driver's instance of the xddx interface.
 *
 * Which path (vmware_bootstrap.c:232-258, configure.ac:87-153): the driver
 * is built without BUILD_VMWGFX (no libdrm, no xatracker), so VMwarePciProbe
 * hooks the legacy path and VMwarePreinitStub logs "Driver was compiled
 * without KMS- and 3D support." The vmwgfx path (upstream vmwgfx/, saa/) is
 * not compiled.
 *
 * Resources the driver uses (VMWAREPreInit, VMWAREInitFIFO, VMWAREMapMem,
 * vgaHW):
 *  - the SVGA index and value ports, PCI BAR0 + 0 and + 1, 32-bit accesses
 *    (vmwareReadReg/vmwareWriteReg; the value port access is unaligned, as
 *    upstream notes), through port_in32/port_out32;
 *  - the FIFO, SVGA_REG_MEM_START / SVGA_REG_MEM_SIZE (PCI BAR2,
 *    XDDX_MAP_REGISTERS): the driver dereferences the mapping directly
 *    (vmwareWriteWordToFIFO), nothing goes through reg_read/reg_write;
 *  - video memory, SVGA_REG_FB_START / SVGA_REG_VRAM_SIZE (PCI BAR1,
 *    XDDX_MAP_FRAMEBUFFER): mapped; written by the driver only when a screen
 *    is not attached (the ScreenInit clear of FB_SIZE bytes);
 *  - VGA ports 3C0h-3DFh (3B0h-3BBh on a monochrome base) and, in text mode,
 *    the A0000h window (vgaHWSave/vgaHWRestore fonts).
 * No PCI configuration access, no interrupt, no bus mastering. */
#ifndef CIUKI_VMWARE_PORT_H
#define CIUKI_VMWARE_PORT_H
#include "../../../src/kernel/drivers/video/xddx/include/xddx_port.h"

/* VMWAREPreInit's smallest initial mode (VMW_MIN_INITIAL_WIDTH/HEIGHT). */
#define VMWARE_PORT_MIN_ATTACH_WIDTH 800u
#define VMWARE_PORT_MIN_ATTACH_HEIGHT 600u

/* The drain of the last vmware_port_fifo_release (PATCHES.md item 12): how
 * many legacy syncs (vmwareWaitForFB) it took for SVGA_FIFO_NEXT_CMD to equal
 * SVGA_FIFO_STOP, and the FIFO registers after its last sync. */
struct vmware_drain {
    uint32_t syncs;             /* 1: the first sync emptied the FIFO; 0: none ran */
    uint32_t elapsed_us;
    uint32_t min, max, next_cmd, stop; /* SVGA_FIFO_MIN/MAX/NEXT_CMD/STOP after the last sync */
    uint32_t pending_word;      /* the word at STOP while NEXT_CMD != STOP: the first command not consumed */
    int result;                 /* 0, -EIO (not drained, not mapped), -ETIMEDOUT (BUSY never 0) */
};

struct vmware_info {
    enum xddx_state state;
    uint16_t chipset;               /* PCI device id */
    uint32_t capabilities;          /* SVGA_REG_CAPABILITIES as PreInit read it */
    uint32_t vram_bytes;            /* SVGA_REG_VRAM_SIZE */
    uint32_t fb_phys;               /* SVGA_REG_FB_START */
    uint32_t fifo_phys, fifo_bytes; /* SVGA_REG_MEM_START, SVGA_REG_MEM_SIZE & ~3 */
    unsigned max_width, max_height; /* SVGA_REG_MAX_WIDTH/HEIGHT */
    unsigned width, height;         /* ModeReg: what the device was programmed to */
    unsigned bpp, depth, pitch_bytes;
    uint32_t fb_offset, fb_size;    /* SVGA_REG_FB_OFFSET, SVGA_REG_FB_SIZE after the mode set */
    uint32_t red_mask, green_mask, blue_mask; /* the X screen's (from the device's weights) */
    bool primary;                   /* xf86IsPrimaryPci */
    bool hw_cursor;                 /* vmwareCursorInit registered a cursor */
    bool alpha_cursor;              /* ...with the ARGB entry points (SVGA_CAP_ALPHA_CURSOR) */
    bool damage;                    /* ShadowFBInit2 registered the update callback */
    bool xinerama, video;           /* VMware Xinerama extension, Xv overlay adaptor */
    bool fifo_owned;                /* the FIFO is configured by the driver (not lent) */
    bool scanout_kept;              /* vmware_port_attach: the presenter's frame was not cleared */
    bool saved_enable, saved_fifo;  /* SavedReg: SVGA_REG_ENABLE, SVGA_REG_CONFIG_DONE before the driver */
    unsigned engine_timeouts, messages, extensions;
    uint64_t fifo_releases, fifo_reclaims;
    struct vmware_drain drain;      /* the last release's drain */
    uint64_t drains_resynced;       /* releases whose FIFO the first sync left not empty */
    uint64_t resyncs;               /* the further syncs those releases ran */
};
/* PciProbe(PROBE_DETECT) on the upstream VMwareDeviceMatch table
 * (15ad:0405, 15ad:0710). -ENODEV when the PCI id is not in it. */
int vmware_port_open(const struct xddx_pci *, const struct xddx_services *, const struct xddx_option *, unsigned,
                     struct xddx **);
void vmware_port_info(const struct xddx *, struct vmware_info *);
/* Read-only. 0 when the layout and mode are inside the limits VMWAREPreInit
 * sets before it has read the device (depth 8/15/16/24 with its bpp,
 * xf86ValidateModes: pitch 256 or more, height 128 or more, clock 1 kHz to
 * 400 GHz) and, when vram_kb is given, the frame fits. An attached screen
 * (the next vmware_port_attach) needs 800x600 or more, the driver's own
 * default mode; an explicit one needs a default mode of that size. The
 * device's own limits (SVGA_REG_MAX_WIDTH/HEIGHT, host bpp without
 * SVGA_CAP_8BIT_EMULATION) are checked by PreInit and fail the enter. */
int vmware_port_mode_valid(uint16_t device, const struct xddx_layout *, const struct xddx_mode *, unsigned vram_kb);
/* Explicit mode: a server run whose Display subsection names the mode, so
 * that VMWAREPreInit's virtual size is the mode itself (the legacy driver
 * never programs less than its virtual size, VMWAREModeInit). The clear of
 * the frame at ScreenInit is upstream's. A screen entered by
 * vmware_port_attach is closed first. */
int vmware_port_enter(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
/* Attach at the firmware's geometry (PATCHES.md item 6): PreInit and
 * ScreenInit with the driver's own default mode, which is the device's
 * current size (800x600 or more); VMWAREModeInit programs that size, the
 * host bpp and SVGA_REG_ENABLE, and the frame memory is not cleared. The
 * caller compares vmware_port_info with its frame and leaves on a mismatch.
 * Any open screen is closed first. */
int vmware_port_attach(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int vmware_port_leave(struct xddx *);
int vmware_port_close(struct xddx *);
void vmware_port_destroy(struct xddx *);
const char *vmware_port_fault(const struct xddx *);
void vmware_port_fault_clear(struct xddx *);
/* vmwareWaitForFB: SVGA_REG_SYNC, then SVGA_REG_BUSY until it reads 0.
 * -ETIMEDOUT past the xddx engine budget (fault latched). -EBUSY while the
 * FIFO is lent. */
int vmware_port_sync(struct xddx *);
/* Damage presentation: ShadowFB's callbacks as the driver registered them.
 * begin (VMWAREPreDirtyBBUpdate) before the CPU writes the rectangle, end
 * (VMWAREPostDirtyBBUpdate: SVGA_CMD_UPDATE through the FIFO) after it;
 * vmware_port_update_all is vmwareSendSVGACmdUpdateFullScreen. Commands are
 * queued: vmware_port_sync proves the host consumed them. -EBUSY while the
 * FIFO is lent. */
int vmware_port_damage_begin(struct xddx *, int x, int y, int w, int h);
int vmware_port_damage_end(struct xddx *, int x, int y, int w, int h);
int vmware_port_update_all(struct xddx *);
/* Hardware cursor (vmwarecurs.c): 64x64 two-colour image through
 * SVGA_CMD_DEFINE_CURSOR, position and visibility through the cursor
 * registers. source/mask as xddx_cursor_image; hot_x/hot_y is the hotspot the
 * server shows UseHWCursor. -EOPNOTSUPP: no SVGA_CAP_CURSOR/CURSOR_BYPASS,
 * or 8 bpp (vmwareUseHWCursor). -EBUSY while the FIFO is lent. */
int vmware_port_cursor_image(struct xddx *, const uint8_t source[64 * 8], const uint8_t mask[64 * 8],
                             unsigned hot_x, unsigned hot_y);
/* ARGB cursor (vmwarecurs.c vmwareUseHWCursorARGB/vmwareLoadCursorARGB:
 * SVGA_CMD_DEFINE_ALPHA_CURSOR, registered only with SVGA_CAP_ALPHA_CURSOR):
 * width x height premultiplied ARGB words, at most 64x64, more than 8 bpp.
 * -EOPNOTSUPP: no alpha cursor on this device or the driver declined it
 * (the caller keeps its software cursor). -EBUSY while the FIFO is lent. */
int vmware_port_cursor_argb(struct xddx *, unsigned width, unsigned height, unsigned hot_x, unsigned hot_y,
                            const uint32_t *argb);
int vmware_port_cursor_colors(struct xddx *, uint32_t bg, uint32_t fg);
/* Position and visibility: cursor registers only (vmwarecurs.c:194-262), so
 * also while the FIFO is lent (PATCHES.md item 11). */
int vmware_port_cursor_move(struct xddx *, int x, int y);
int vmware_port_cursor_show(struct xddx *, bool);
/* The legacy path registers no DPMS function (no xf86DPMSInit in vmware.c):
 * -EOPNOTSUPP. Blanking is VMWARESaveScreen -> vgaHWSaveScreen. */
int vmware_port_dpms(struct xddx *, int mode);
int vmware_port_blank(struct xddx *, bool);
int vmware_port_palette(struct xddx *, unsigned first, unsigned count, const uint8_t *rgb);
/* FIFO hand-over to the vmwgfx kernel port (one FIFO user at a time,
 * docs/design/f7-family-vmware-svga3d.md S3), the X server's role around
 * another FIFO client. release: VMWARERestore's FIFO steps, vmwareWaitForFB
 * and then, only with the drain proved (SVGA_REG_BUSY 0 within the budget and
 * SVGA_FIFO_NEXT_CMD == SVGA_FIFO_STOP), VMWAREStopFIFO (SVGA_REG_CONFIG_DONE
 * 0, the FIFO unmapped). A BUSY 0 with the FIFO not yet empty runs the legacy
 * sync again until it is, within the xddx engine budget (at most about 2x
 * XDDX_ENGINE_BUDGET_US: the budget is checked after each sync; PATCHES.md item 12;
 * struct vmware_drain records it). The mode registers, SVGA_REG_ENABLE and the cursor
 * registers are left as they are: the next user saves and restores
 * SVGA_REG_ENABLE/CONFIG_DONE/TRACES itself. reclaim: VMWAREEnterVT's FIFO
 * step, VMWAREInitFIFO (map, sync, MIN/MAX/NEXT_CMD/STOP, CONFIG_DONE 1); the
 * caller then redefines its cursor and sends a full update. Both are no-ops
 * in the state they establish. -ETIMEDOUT: SVGA_REG_BUSY never read 0 (fault
 * "engine_timeout" latched, nothing stopped); -EIO: not mappable, or the FIFO
 * still not empty when the budget ran out (fault "fifo_not_drained" latched,
 * nothing stopped). */
int vmware_port_fifo_release(struct xddx *);
int vmware_port_fifo_reclaim(struct xddx *);
#endif

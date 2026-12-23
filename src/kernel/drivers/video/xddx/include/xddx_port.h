/* xddx: the CiukiOS X server service layer shared by every X.Org DDX port
 * (lead decision 2026-11-16 15:12). Private kernel interface, not a userspace
 * or SDK ABI. SPDX-License-Identifier: MIT
 *
 * A DDX port compiles its unmodified upstream driver against
 *   - the xorg-server headers and modules vendored once in
 *     third_party/xorg-server-headers (xf86str.h, vgaHW, XAA, cursor, ...),
 *   - include/: the device-independent X server, libpciaccess and C library
 *     subset those need (xddx_dix.h and the per-name wrappers),
 *   - xserver.c: the X server services drivers call (memory, messages, device
 *     access with wait supervision, PCI entity and options, depth/visual/mode
 *     helpers, XAA/cursor/DPMS/colormap/DGA/Xv registration),
 *   - server.c: the X server's role around a driver (this interface): which
 *     registered entry point runs for which event, in the server's order,
 *   - softfloat.c: binary64 arithmetic for drivers that compute in double.
 * Nothing in the layer programs a chip. One driver instance per combined
 * object (build.py): each driver links its own private copy of these
 * sources, so driver statics and X global names never collide.
 *
 *   xddx_enter   first use of a layout      -> PreInit + ScreenInit
 *                same layout, after leave   -> EnterVT
 *                same layout, active        -> SwitchMode
 *                other layout               -> CloseScreen, then the new
 *                                              layout's ScreenInit
 *   xddx_leave                              -> LeaveVT
 *   xddx_close                              -> CloseScreen
 *   2D, cursor, DPMS, palette               -> the function pointers the
 *                                              driver registered */
#ifndef CIUKI_XDDX_PORT_H
#define CIUKI_XDDX_PORT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "xddx_services.h"
struct xddx_pci {
    uint16_t vendor, device;
    uint8_t revision;
    uint64_t bar0;
    bool primary; /* the VGA-enabled adapter (xf86IsPrimaryPci) */
    uint64_t bar[6], bar_bytes[6]; /* bar[0] == bar0; zero: absent */
    uint16_t domain;
    uint8_t bus, dev, func; /* actual bound function; read-only PCI discovery */
};
/* X server configuration options (xorg.conf Option lines). No entry selects
 * every upstream default. Frequency options are given in kHz. */
/* One X screen configuration: what a server run fixes at PreInit. */
struct xddx_layout {
    unsigned bpp;   /* 8, 16, 24 or 32 bits per framebuffer pixel */
    unsigned depth; /* 8, 15, 16 or 24 */
    unsigned pitch_pixels; /* pScrn->displayWidth */
};
struct xddx_mode {
    unsigned width, height;
    unsigned refresh; /* Hz; 0 selects the 60 Hz entry (or the nearest above) */
};
enum xddx_state { XDDX_CLOSED, XDDX_ACTIVE, XDDX_AWAY, XDDX_BORROWED_3D };
#define XDDX_MAX_SCREENS 6u
struct xddx;
struct xddx_driver;

/* The driver's Probe with PROBE_DETECT. -ENODEV when the PCI id is not in
 * the driver's chipset table. */
int xddx_open(const struct xddx_driver *, const struct xddx_pci *, const struct xddx_services *,
              const struct xddx_option *, unsigned options, struct xddx **);
int xddx_enter(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int xddx_leave(struct xddx *);
int xddx_close(struct xddx *);
/* Checked destruction: a close/release failure (checked profile, owner
 * stop proof, AGP objects still bound) retains the instance, its mappings
 * and outstanding resources for a retry; the platform keeps their leases
 * and backing. Success invalidates p. (fx-ddxriva, fx-ddxintel) */
int xddx_destroy(struct xddx *);
enum xddx_state xddx_state(const struct xddx *);
/* 2D. -EOPNOTSUPP: the driver does not offer the primitive on this chip or
 * depth (nothing was written). -ETIMEDOUT: the engine did not answer; the
 * fault is latched and the caller must stop using the engine. */
int xddx_sync(struct xddx *);
/* One nonblocking event/timer turn on the serialized display worker.
 * Requires ACTIVE VT ownership and no CPU pixmap access. Returns the number
 * of ready native descriptors or negative errno; never sleeps or owns IRQs. */
int xddx_dispatch(struct xddx *);
/* One native request on a server with DRI1 screens (xddx/dri.c,
 * fx-intelops round 6): begin runs the DRI module's wakeup (DRILock, the
 * DDX's SwapContext in) and answers -EBUSY when the DRM lock cannot be had;
 * end runs its block (SwapContext out, DRIUnlock). No-ops without a DRI
 * screen. */
int xddx_request_begin(struct xddx *);
void xddx_request_end(struct xddx *);
/* Private display-owner admission. The owner holds the disjoint framebuffer
 * leases for every additional row, excludes cursor/rings/3D allocations and
 * validates holes between visible and offscreen bands before every primitive.
 * 0 revokes the admission. No allocation, claim or hardware reset here. */
int xddx_resident_rows(struct xddx *, unsigned rows);
/* Upstream AdjustFrame, after sync; row 0 or a whole admitted visible page.
 * The adapter checks its chip's byte alignment/address limit first. */
int xddx_adjust_frame(struct xddx *, unsigned row);
/* VGA-compatible DDX viewport retrace sequence with clock/poll bounds. */
int xddx_wait_vblank(struct xddx *);
/* Serialized by the single display/DRM owner. Handoff flushes 2D; handback
 * requires gpu_quiesce's bounded stop proof and the driver's original ring
 * refresh. Refusal retains ownership/backing; never call Mesa concurrently.
 * Ports without the driver hook/proof capability return EOPNOTSUPP. */
int xddx_handoff_3d(struct xddx *);
int xddx_handback_2d(struct xddx *);
int xddx_fill(struct xddx *, int x, int y, int w, int h, uint32_t pixel);
int xddx_copy(struct xddx *, int sx, int sy, int dx, int dy, int w, int h);
/* XAA CopyArea dispatch for one clipped rectangle (xaaCpyArea.c), with
 * independently selected horizontal/vertical overlap directions. */
int xddx_copy_area(struct xddx *, int sx, int sy, int dx, int dy, int w, int h);
int xddx_pattern(struct xddx *, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg);
/* bits: w x h, MSB first, each row padded to 32 bits (stride in bytes). */
int xddx_expand(struct xddx *, int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg);
/* Native-format rows; rop is an X GC function. */
int xddx_image(struct xddx *, int x, int y, int w, int h, const void *rows, unsigned stride, int rop);
/* Hardware cursor. source/mask: X bitmap format, 64 rows of 8 bytes, least
 * significant bit of each byte leftmost, as xf86SetCursor receives them. */
int xddx_cursor_image(struct xddx *, const uint8_t source[64 * 8], const uint8_t mask[64 * 8]);
/* fx-svga round 2. xf86CursorSetCursor's decision for the next image
 * (ramdac/xf86Cursor.c:337-345): a core cursor of the driver's maximum size
 * with this hotspot is shown to the driver's UseHWCursor, when it registered
 * one. 0: hardware cursor; -EOPNOTSUPP: the driver declines (the caller keeps
 * its software cursor). Ports whose glue never calls it are unchanged: their
 * UseHWCursor is not consulted, as before. */
int xddx_cursor_use(struct xddx *, unsigned hot_x, unsigned hot_y);
/* fx-svga round 2. An ARGB cursor (premultiplied 32-bit A,R,G,B words,
 * rows top to bottom) shown to the driver's UseHWCursorARGB and loaded with
 * its LoadCursorARGB, as xf86CursorSetCursor/xf86SetCursor do for a cursor
 * with an argb image (xorg-server 1.7.7 ramdac/xf86Cursor.c:338-340,
 * xf86HWCurs.c:131-145). Visibility stays as xddx_cursor_show left it.
 * -EOPNOTSUPP: no ARGB entry points (driver, or a server built without
 * RENDER) or the driver declines (the caller keeps a software cursor). */
int xddx_cursor_argb(struct xddx *, unsigned width, unsigned height, unsigned hot_x, unsigned hot_y,
                     const uint32_t *argb);
int xddx_cursor_colors(struct xddx *, uint32_t bg, uint32_t fg);
/* f7-family-radeon-r300 21.22. The platform sprite's cursor, as
 * xf86CursorSetCursor (ramdac/xf86Cursor.c:296-374, xorg-server 1.7.7)
 * receives it: the server retains a copy as CurrentCursor and decides as
 * upstream (ForceHWCursorCount, or the driver's UseHWCursor /
 * UseHWCursorARGB and its maximum size, only while the VT is held). Mono:
 * source/mask in xddx_cursor_image's 64 x 8 byte format; ARGB: argb (rows
 * top to bottom, at most XDDX_RAMDAC_ARGB_MAX square; source/mask may also
 * be given, for a driver without LoadCursorARGB). x, y: top-left, as
 * xddx_cursor_move. NULL removes the cursor. 0: the hardware shows it;
 * -EOPNOTSUPP: the platform draws it (SWCursor). The services' optional
 * sprite callback is told of every SWCursor change, also those of
 * xf86ForceHWCursor; xddx_cursor_software reads it at any time. */
struct xddx_cursor_def {
    unsigned width, height, hot_x, hot_y;
    const uint8_t *source, *mask;
    const uint32_t *argb;
    uint32_t bg, fg;
};
int xddx_cursor_set(struct xddx *, const struct xddx_cursor_def *, int x, int y);
bool xddx_cursor_software(const struct xddx *);
int xddx_cursor_move(struct xddx *, int x, int y);
int xddx_cursor_show(struct xddx *, bool);
/* 0 on, 1 standby, 2 suspend, 3 off (DPMSMode*). */
int xddx_dpms(struct xddx *, int mode);
int xddx_blank(struct xddx *, bool);
/* rgb: count * 3 bytes, 8 bits per gun; loaded with the DAC width the driver
 * gave xf86HandleColormaps. */
int xddx_palette(struct xddx *, unsigned first, unsigned count, const uint8_t *rgb);
/* fx-svga round 2. ShadowFB's damage callbacks of a driver that draws
 * nothing itself and is told which screen rectangles changed (ShadowFBInit2:
 * xf86-video-vmware sends SVGA_CMD_UPDATE from its postRefresh). begin: the
 * preRefresh callback, before the CPU writes the rectangle; end: the
 * postRefresh callback, after it. -EOPNOTSUPP: the driver registered none.
 * The rectangle must lie inside the screen. */
int xddx_damage_begin(struct xddx *, int x, int y, int w, int h);
int xddx_damage_end(struct xddx *, int x, int y, int w, int h);
/* Last latched fault (NULL: none) and clear. */
const char *xddx_fault(const struct xddx *);
void xddx_fault_clear(struct xddx *);
/* Presenter/exclusive owner only. Retains the screen and its client/BO IDs.
 * Failure keeps admission closed; generic fault clearing cannot release it. */
int xddx_recover(struct xddx *, bool verified_vt_return);
/* fx-chromerec Part 10: xddx_enter's post-EnterVT colormap/screen-saver
 * step for a recovery-published return (chrome_port_vt_reenter). */
int xddx_vt_colormap(struct xddx *);
#endif

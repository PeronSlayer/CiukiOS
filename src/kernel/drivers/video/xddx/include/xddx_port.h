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

enum xddx_map_kind {
    XDDX_MAP_REGISTERS,  /* the driver's register aperture (a PCI memory range) */
    XDDX_MAP_FRAMEBUFFER,/* video memory (a write-combined PCI range); see xddx_services.map */
    XDDX_MAP_VGA         /* legacy A0000h window (font planes), 64 KiB */
};
/* Platform services. Mappings and port access come from leases the caller
 * already owns; the port never creates a hardware owner of its own. */
struct xddx_services {
    void *ctx;
    /* Drivers may dereference the returned pointers directly (image transfer
     * areas, cursor images); each driver port documents which parts. All
     * other register access goes through reg_read/reg_write with the offset
     * inside the register aperture.
     * Between xddx_leave and the next xddx_enter the server accesses
     * none of its mappings: the platform may withdraw their backing (to give
     * the device to the firmware) provided the same addresses are valid
     * again before it enters. Otherwise it must close the port first. */
    int (*map)(void *, enum xddx_map_kind, uint64_t physical, uint32_t bytes, void **);
    void (*unmap)(void *, enum xddx_map_kind, void *, uint32_t bytes);
    uint32_t (*reg_read)(void *, uint32_t offset, unsigned width);
    void (*reg_write)(void *, uint32_t offset, unsigned width, uint32_t value);
    uint8_t (*port_in)(void *, uint16_t port);
    void (*port_out)(void *, uint16_t port, uint8_t value);
    void (*delay_us)(void *, unsigned);
    uint64_t (*now_us)(void *);
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    /* First `bytes` of the video BIOS image; negative errno when unavailable. */
    int (*rom)(void *, uint8_t *out, unsigned bytes);
    /* Optional. X_ERROR/X_WARNING driver messages, already formatted. */
    void (*log)(void *, const char *);
};
struct xddx_pci {
    uint16_t vendor, device;
    uint8_t revision;
    uint64_t bar0;
    bool primary; /* the VGA-enabled adapter (xf86IsPrimaryPci) */
    uint64_t bar[6], bar_bytes[6]; /* bar[0] == bar0; zero: absent */
};
/* X server configuration options (xorg.conf Option lines). No entry selects
 * every upstream default. Frequency options are given in kHz. */
struct xddx_option { const char *name, *value; };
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
enum xddx_state { XDDX_CLOSED, XDDX_ACTIVE, XDDX_AWAY };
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
void xddx_destroy(struct xddx *);
enum xddx_state xddx_state(const struct xddx *);
/* 2D. -EOPNOTSUPP: the driver does not offer the primitive on this chip or
 * depth (nothing was written). -ETIMEDOUT: the engine did not answer; the
 * fault is latched and the caller must stop using the engine. */
int xddx_sync(struct xddx *);
int xddx_fill(struct xddx *, int x, int y, int w, int h, uint32_t pixel);
int xddx_copy(struct xddx *, int sx, int sy, int dx, int dy, int w, int h);
int xddx_pattern(struct xddx *, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg);
/* bits: w x h, MSB first, each row padded to 32 bits (stride in bytes). */
int xddx_expand(struct xddx *, int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg);
/* Native-format rows; rop is an X GC function. */
int xddx_image(struct xddx *, int x, int y, int w, int h, const void *rows, unsigned stride, int rop);
/* Hardware cursor. source/mask: X bitmap format, 64 rows of 8 bytes, least
 * significant bit of each byte leftmost, as xf86SetCursor receives them. */
int xddx_cursor_image(struct xddx *, const uint8_t source[64 * 8], const uint8_t mask[64 * 8]);
int xddx_cursor_colors(struct xddx *, uint32_t bg, uint32_t fg);
int xddx_cursor_move(struct xddx *, int x, int y);
int xddx_cursor_show(struct xddx *, bool);
/* 0 on, 1 standby, 2 suspend, 3 off (DPMSMode*). */
int xddx_dpms(struct xddx *, int mode);
int xddx_blank(struct xddx *, bool);
/* rgb: count * 3 bytes, 8 bits per gun; loaded with the DAC width the driver
 * gave xf86HandleColormaps. */
int xddx_palette(struct xddx *, unsigned first, unsigned count, const uint8_t *rgb);
/* Last latched fault (NULL: none) and clear. */
const char *xddx_fault(const struct xddx *);
void xddx_fault_clear(struct xddx *);
#endif

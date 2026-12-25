/* CiukiOS display events on the X.Org 3dfx DDX port (fx-gap61, tdfxddx).
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * No register programming lives here or in driver.c: the chip is programmed
 * only by third_party/xf86-video-tdfx-1.5.0 (upstream driver, its generated
 * compilation view and the X server vgaHW) through its port interface
 * (ciuki/tdfx_port.h).
 *
 *   shell screen (driver start)        tdfx_port_attach: PreInit, ScreenInit
 *                                      with the firmware's mode kept (only
 *                                      the engine, FIFO and cursor are set
 *                                      up); EnterVT after a stop
 *   driver stop, exclusive lease taken tdfx_port_leave: LeaveVT (kept: the
 *                                      engine state and FIFO only)
 *   application mode (mode provider)   tdfx_port_enter on the application's
 *                                      layout: an explicit mode set
 *                                      (ScreenInit/TDFXModeInit, SwitchMode)
 *   provider end                       tdfx_port_leave: LeaveVT restores the
 *                                      firmware's registers
 *   3D owner sections (Mesa tdfx)      tdfx_port_fifo_release/_reclaim */
#ifndef CIUKI_TDFX_DDX_H
#define CIUKI_TDFX_DDX_H
#include <ciuki/accel.h>
#include "../../../../../third_party/xf86-video-tdfx-1.5.0/ciuki/tdfx_port.h"

/* First-fit allocator over a fixed buffer: the X server records the driver
 * allocates (mode lists, ScrnInfoRec, TDFXRec with two 2 KiB DAC tables,
 * vgaHW state, XAA and Xv records) exceed the kernel heap's request limit. */
#define TDFX_ARENA_BYTES (192u * 1024u)
struct tdfx_arena {
    uint8_t *bytes;   /* lowmem2: TDFX_ARENA_BYTES of NORMAL pages, taken by the first
                       * allocation of an opened port, returned when the last block
                       * is freed (the port closed); never image .bss */
    bool ready;
    uint32_t in_use, peak, refused;
    uint32_t backings, releases; /* page runs taken and returned */
};
void *tdfx_arena_alloc(struct tdfx_arena *, size_t);
void tdfx_arena_free(struct tdfx_arena *, void *);
/* Takes the backing now (a driver start refuses cleanly without it);
 * tdfx_arena_trim returns it while no block is live. */
int tdfx_arena_reserve(struct tdfx_arena *);
void tdfx_arena_trim(struct tdfx_arena *);

struct tdfx_ddx {
    const struct xddx_services *services; /* platform: leases, ports, time */
    struct xddx *port;
    struct xddx_pci pci;
    uint16_t subvendor, subdevice; /* the board (tdfx_port_open) */
    struct xddx_layout layout; /* the shell screen's */
    struct xddx_mode mode;
    struct fb_device fb;
    uint32_t resident_first,resident_end;
    bool screen, lease, shape, released; /* screen: the shell's frame is entered */
    const char *reason;
    uint8_t source[512], mask[512];
    struct tdfx_engine_context desktop;
    bool desktop_saved;
};
/* The five PCI ids of upstream tdfx_device_match (121a:0003/0004/0005/0007/0009). */
bool tdfx_ddx_device(uint16_t vendor, uint16_t device);
/* Read-only. The X screen configuration and mode a framebuffer corresponds
 * to; false when the DDX has no such mode (the firmware path stays). */
bool tdfx_ddx_describe(uint16_t device, const struct fb_device *, uint32_t vram_bytes,
                       struct xddx_layout *, struct xddx_mode *);
/* Shell screen: the firmware's mode is kept (tdfx_port_attach). */
int tdfx_ddx_start(struct tdfx_ddx *, const struct xddx_pci *, const struct fb_device *, uint32_t vram_bytes);
int tdfx_ddx_stop(struct tdfx_ddx *);
void tdfx_ddx_close(struct tdfx_ddx *);
unsigned tdfx_ddx_capabilities(const struct tdfx_ddx *); /* bit 0 rectangles, bit 1 cursor */
int tdfx_ddx_sync(struct tdfx_ddx *);
int tdfx_ddx_fill(struct tdfx_ddx *, const struct fb_rect *, uint32_t);
int tdfx_ddx_copy(struct tdfx_ddx *, const struct fb_rect *, int32_t dx, int32_t dy);
int tdfx_ddx_pattern(struct tdfx_ddx *, const struct fb_rect *, const uint8_t[8], uint32_t fg, uint32_t bg);
int tdfx_ddx_cursor_set(struct tdfx_ddx *, const struct accel_cursor *);
int tdfx_ddx_cursor_move(struct tdfx_ddx *, int32_t, int32_t);
int tdfx_ddx_cursor_show(struct tdfx_ddx *, bool);
int tdfx_ddx_dpms(struct tdfx_ddx *, int mode);
/* Hands command FIFO 0 to the 3D owner and back (tdfx_port.h). While
 * released, every 2D request answers -EBUSY. */
int tdfx_ddx_fifo_release(struct tdfx_ddx *);
int tdfx_ddx_fifo_reclaim(struct tdfx_ddx *);
/* Application modes, with the shell screen's engine stopped. bpp 8 or 16
 * (5-6-5), pitch in bytes. */
bool tdfx_ddx_app_mode(uint16_t device, unsigned width, unsigned height, unsigned bpp, unsigned pitch,
                       uint32_t vram_bytes, struct xddx_layout *, struct xddx_mode *);
int tdfx_ddx_lease_begin(struct tdfx_ddx *, const struct xddx_pci *, unsigned width, unsigned height,
                         unsigned bpp, unsigned pitch, uint32_t vram_bytes);
/* True while nothing of the driver's may be running: closed or away with no
 * latched engine fault. */
bool tdfx_ddx_quiet(const struct tdfx_ddx *);
int tdfx_ddx_lease_end(struct tdfx_ddx *);
int tdfx_ddx_reset(struct tdfx_ddx *);
#endif

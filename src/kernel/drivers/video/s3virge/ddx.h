/* CiukiOS display events on the X.Org S3 ViRGE DDX port.
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * No register programming lives here or in driver.c: the chip is programmed
 * only by third_party/xf86-video-s3virge-1.10.4 (unmodified upstream driver
 * and X server vgaHW) through its port interface (ciuki/s3v_port.h).
 *
 *   shell screen mode (driver start) s3v_port_enter: ScreenInit/ModeInit,
 *                                      EnterVT after a stop
 *   driver stop, exclusive lease taken s3v_port_leave: LeaveVT
 *   application mode (mode provider)   s3v_port_enter on the application's
 *                                      layout: SwitchMode inside one layout,
 *                                      CloseScreen + ScreenInit across them
 *   provider end                       s3v_port_leave: LeaveVT
 *   recovery                           upstream S3VGEReset inside the above */
#ifndef CIUKI_S3VIRGE_DDX_H
#define CIUKI_S3VIRGE_DDX_H
#include <ciuki/accel.h>
#include "../../../../../third_party/xf86-video-s3virge-1.10.4/ciuki/s3v_port.h"

/* First-fit allocator over a fixed buffer: the X server records the driver
 * allocates (mode lists, ScrnInfoRec, vgaHW state) exceed the kernel heap's
 * request limit. */
#define VIRGE_ARENA_BYTES (160u * 1024u)
struct virge_arena {
    uint8_t *bytes;   /* lowmem2: VIRGE_ARENA_BYTES of NORMAL pages, taken by the first
                       * allocation of an opened port, returned when the last block
                       * is freed (the port closed); never image .bss */
    bool ready;
    uint32_t in_use, peak, refused;
    uint32_t backings, releases; /* page runs taken and returned */
};
void *virge_arena_alloc(struct virge_arena *, size_t);
void virge_arena_free(struct virge_arena *, void *);
/* Takes the backing now (a driver start refuses cleanly without it);
 * virge_arena_trim returns it while no block is live. */
int virge_arena_reserve(struct virge_arena *);
void virge_arena_trim(struct virge_arena *);

struct virge_ddx {
    const struct xddx_services *services; /* platform: leases, ports, time */
    struct xddx *port;
    struct xddx_pci pci;
    struct xddx_layout layout; /* the shell screen's */
    struct xddx_mode mode;
    struct fb_device fb;
    bool cursor_page;   /* the last VRAM page is outside the visible frame */
    bool screen, lease, shape; /* screen: the shell's mode is entered */
    const char *reason;
    struct xddx_option option;
    uint8_t source[512], mask[512];
};
/* The eight PCI ids of S3VPciChipsets (5333:xxxx). */
bool virge_ddx_device(uint16_t vendor, uint16_t device);
/* Read-only. The X screen configuration and mode a framebuffer corresponds
 * to; false when the DDX has no such mode (the firmware keeps the mode). */
bool virge_ddx_describe(uint16_t device, const struct fb_device *, uint32_t vram_bytes,
                        struct xddx_layout *, struct xddx_mode *);
/* cursor_page: the platform mapped the last page of video memory (the
 * hardware cursor image); without it the port runs with Option "SWCursor". */
int virge_ddx_start(struct virge_ddx *, const struct xddx_pci *, const struct fb_device *, uint32_t vram_bytes,
                    bool cursor_page);
int virge_ddx_stop(struct virge_ddx *);
void virge_ddx_close(struct virge_ddx *);
unsigned virge_ddx_capabilities(const struct virge_ddx *); /* bit 0 rectangles, bit 1 cursor */
int virge_ddx_sync(struct virge_ddx *);
int virge_ddx_fill(struct virge_ddx *, const struct fb_rect *, uint32_t);
int virge_ddx_copy(struct virge_ddx *, const struct fb_rect *, int32_t dx, int32_t dy);
int virge_ddx_pattern(struct virge_ddx *, const struct fb_rect *, const uint8_t[8], uint32_t fg, uint32_t bg);
int virge_ddx_cursor_set(struct virge_ddx *, const struct accel_cursor *);
int virge_ddx_cursor_move(struct virge_ddx *, int32_t, int32_t);
int virge_ddx_cursor_show(struct virge_ddx *, bool);
int virge_ddx_dpms(struct virge_ddx *, int mode);
/* Application modes, with the shell screen's engine stopped. bpp 8 or 16 (5-6-5),
 * pitch in bytes. */
bool virge_ddx_app_mode(uint16_t device, unsigned width, unsigned height, unsigned bpp, unsigned pitch,
                        uint32_t vram_bytes, struct xddx_layout *, struct xddx_mode *);
int virge_ddx_lease_begin(struct virge_ddx *, const struct xddx_pci *, unsigned width, unsigned height,
                          unsigned bpp, unsigned pitch, uint32_t vram_bytes, bool cursor_page);
/* True while nothing of the driver's may be running: closed or away with no
 * latched engine fault. */
bool virge_ddx_quiet(const struct virge_ddx *);
int virge_ddx_lease_end(struct virge_ddx *);
#endif

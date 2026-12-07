/* CiukiOS display events on the X.Org Mach64 DDX port (xf86-video-mach64
 * 6.9.7, fx-gap61 mach64ddx). SPDX-License-Identifier: GPL-2.0-only
 *
 * No register programming lives here or in driver.c: the chip's mode, panel,
 * 2D engine, cursor and DPMS are programmed only by
 * third_party/xf86-video-mach64-6.9.7 through its port interface
 * (ciuki/m64_port.h).
 *
 *   shell screen (driver start)     m64_port_attach at the firmware's geometry:
 *                                   PreInit + ScreenInit with the firmware's
 *                                   scanout kept (no CRTC/PLL/LCD/DSP/DAC
 *                                   write; draw engine and cursor only)
 *   driver stop, exclusive lease    m64_port_leave: LeaveVT (engine and cursor
 *                                   state back; the mode was never changed)
 *   native desktop (fx-m64true)     m64_port_enter on a desktop layout the
 *                                   BIOS lacks (32 bpp): the same lease path
 *   application mode (provider)     m64_port_enter on the application's layout:
 *                                   an explicit mode change, programmed by the
 *                                   driver incl. the LCD panel stretch
 *   provider end                    m64_port_leave: LeaveVT restores every
 *                                   register ScreenInit saved (CRTC, PLL, DSP,
 *                                   LCD panel, DAC, VGA) = the firmware mode
 *   after a kernel DRI1 submission  m64_port_dri_sync (ATIMach64Sync NeedDRISync)
 *   recovery                        engine fault latched by the xddx waits */
#ifndef CIUKI_MACH64_DDX_H
#define CIUKI_MACH64_DDX_H
#include <ciuki/accel.h>
#include "../../../../../third_party/xf86-video-mach64-6.9.7/ciuki/m64_port.h"

/* First-fit allocator over a fixed buffer: the X server records the driver
 * allocates (ScrnInfoRec, ATIRec with its saved register images, the mode
 * pool) exceed the kernel heap's request limit. */
#define M64DDX_ARENA_BYTES (256u * 1024u)
struct m64ddx_arena {
    uint8_t *bytes;   /* lowmem2: M64DDX_ARENA_BYTES of NORMAL pages, taken by the first
                       * allocation of an opened port, returned when the last block
                       * is freed (the port closed); never image .bss */
    bool ready;
    uint32_t in_use, peak, refused;
    uint32_t backings, releases; /* page runs taken and returned */
};
void *m64ddx_arena_alloc(struct m64ddx_arena *, size_t);
void m64ddx_arena_free(struct m64ddx_arena *, void *);
/* Takes the backing now (a driver start refuses cleanly without it);
 * m64ddx_arena_trim returns it while no block is live. */
int m64ddx_arena_reserve(struct m64ddx_arena *);
void m64ddx_arena_trim(struct m64ddx_arena *);

struct m64ddx {
    const struct xddx_services *services;
    struct xddx *port;
    struct xddx_pci pci;
    struct xddx_layout layout;
    struct xddx_mode mode;
    struct fb_device fb;
    uint32_t resident_first,resident_end,scanout_row;
    bool resident_scanout;
    bool cursor_page, screen, lease, shape; /* lease: an application mode the provider entered */
    const char *reason;
    struct xddx_option option;
    uint8_t source[512], mask[512];
};
/* The upstream mach64_device_match ids (all 34; video-driver-families.md). */
bool m64ddx_device(uint16_t vendor, uint16_t device);
/* Read-only: the X screen configuration of a firmware framebuffer. */
bool m64ddx_describe(uint16_t device, const struct fb_device *, uint32_t vram_bytes,
                     struct xddx_layout *, struct xddx_mode *);
/* cursor_page: the platform mapped the page holding CursorOffset; without it
 * the port runs with Option "SWCursor". */
int m64ddx_start(struct m64ddx *, const struct xddx_pci *, const struct fb_device *, uint32_t vram_bytes,
                 bool cursor_page);
int m64ddx_stop(struct m64ddx *);
void m64ddx_close(struct m64ddx *);
bool m64ddx_quiet(const struct m64ddx *);
unsigned m64ddx_capabilities(const struct m64ddx *); /* bit 0 rectangles, bit 1 cursor */
int m64ddx_sync(struct m64ddx *);
int m64ddx_resident_rows(struct m64ddx *,uint32_t first,uint32_t end);
int m64ddx_adjust_frame(struct m64ddx *,uint32_t row);
int m64ddx_wait_vblank(struct m64ddx *);
int m64ddx_fill(struct m64ddx *, const struct fb_rect *, uint32_t);
int m64ddx_copy(struct m64ddx *, const struct fb_rect *, int32_t dx, int32_t dy);
int m64ddx_pattern(struct m64ddx *, const struct fb_rect *, const uint8_t[8], uint32_t fg, uint32_t bg);
int m64ddx_cursor_set(struct m64ddx *, const struct accel_cursor *);
int m64ddx_cursor_move(struct m64ddx *, int32_t, int32_t);
int m64ddx_cursor_show(struct m64ddx *, bool);
int m64ddx_dpms(struct m64ddx *, int mode);
int m64ddx_dri_sync(struct m64ddx *);
/* Application modes, with the shell screen's engine stopped. bpp 8 or 16
 * (5-6-5), pitch in bytes. */
bool m64ddx_app_mode(uint16_t device, unsigned width, unsigned height, unsigned bpp, unsigned pitch,
                     uint32_t vram_bytes, struct xddx_layout *, struct xddx_mode *);
/* fx-m64true: a native desktop layout, bpp 16 (depth 16) or 32 (depth 24),
 * entered through m64ddx_lease_begin like an application mode. */
bool m64ddx_desktop_mode(uint16_t device, unsigned width, unsigned height, unsigned bpp, unsigned pitch,
                         uint32_t vram_bytes, struct xddx_layout *, struct xddx_mode *);
int m64ddx_lease_begin(struct m64ddx *, const struct xddx_pci *, unsigned width, unsigned height,
                       unsigned bpp, unsigned pitch, uint32_t vram_bytes, bool cursor_page);
int m64ddx_lease_end(struct m64ddx *);
#endif

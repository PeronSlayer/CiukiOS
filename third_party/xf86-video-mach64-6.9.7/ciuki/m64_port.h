/* CiukiOS port boundary of the X.Org Mach64 DDX (xf86-video-mach64 6.9.7).
 * Private kernel interface, not a userspace or SDK ABI.
 * SPDX-License-Identifier: MIT
 *
 * Everything that programs the chip is the upstream driver under
 * ../upstream/src (atipreinit.c through its generated view gen/atipreinit.c,
 * ../PATCHES.md) and the unmodified X server vgaHW module of
 * third_party/xorg-server-headers. The X server's role around the driver is
 * the shared xddx layer (src/kernel/drivers/video/xddx, xddx_port.h); this
 * file adds what is specific to the Mach64 driver: its descriptor, its
 * limits, the DRI coexistence hook and its state report. The m64_port_*
 * names are this driver's instance of the xddx interface.
 *
 * Resources the driver uses (ATIMapApertures, ATIMach64ProbeIO, atividmem.c):
 *  - block I/O registers: PCI BAR1 (256 ports), through port_in/port_in32;
 *  - VGA ports 3C0h-3DFh and 3B4h/3B5h/3BAh, and the A0000h window
 *    (pci_device_map_legacy) on the VGA-enabled adapter;
 *  - the MMIO page of BAR2 (block 1 at +0, block 0 at +400h): XDDX_MAP_REGISTERS;
 *  - the linear aperture (BAR0 base, LinearSize from CONFIG_CNTL):
 *    XDDX_MAP_FRAMEBUFFER. The driver dereferences it only for the 1 KiB
 *    hardware cursor image at CursorOffset (ATIMach64LoadCursorImage). */
#ifndef CIUKI_M64_PORT_H
#define CIUKI_M64_PORT_H
#include "../../../src/kernel/drivers/video/xddx/include/xddx_port.h"

struct m64_info {
    enum xddx_state state;
    uint16_t chipset;          /* PCI device id */
    unsigned chip;             /* upstream ATI_CHIP_* (atichip.h) */
    unsigned video_ram_kb;
    unsigned width, height, bpp, depth, pitch_bytes, clock_khz, refresh;
    /* Mobility / LT Pro / XL panel (atipreinit.c): LCDPanelID < 0: none. */
    int panel_id;
    unsigned panel_width, panel_height, panel_clock_khz;
    bool panel_display, crt_display;   /* OptionPanelDisplay, OptionCRTDisplay */
    bool accel;                        /* ATIMach64AccelInit registered XAA */
    bool solid_fill, copy, pattern_fill, color_expand, image_write;
    bool hw_cursor;
    bool mmio_cache;                   /* OptionMMIOCache */
    uint32_t cursor_offset;            /* CursorOffset in video memory */
    uint32_t linear_base, linear_size; /* aperture the driver mapped */
    uint32_t cpio_base;                /* block I/O base (BAR1) */
    unsigned scissor_bottom;
    unsigned engine_timeouts, retrace_timeouts, messages;
    uint64_t dri_syncs;
};
/* PciProbe(PROBE_DETECT) on the upstream mach64_device_match table.
 * -ENODEV when the PCI id is not in it. */
int m64_port_open(const struct xddx_pci *, const struct xddx_services *,
                  const struct xddx_option *, unsigned options, struct xddx **);
void m64_port_info(const struct xddx *, struct m64_info *);
/* Read-only: is `mode` in the default mode list and inside the limits
 * ATIPreInit gives xf86ValidateModes and ATIValidMode for this layout?
 * vram_kb 0 skips the memory check (before the first PreInit probed it).
 * Panel limits are applied by ATIValidMode during PreInit, not here. */
int m64_port_mode_valid(uint16_t device, const struct xddx_layout *, const struct xddx_mode *,
                        unsigned vram_kb);
int m64_port_enter(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int m64_port_leave(struct xddx *);
int m64_port_close(struct xddx *);
void m64_port_destroy(struct xddx *);
int m64_port_sync(struct xddx *);
int m64_port_fill(struct xddx *, int x, int y, int w, int h, uint32_t pixel);
int m64_port_copy(struct xddx *, int sx, int sy, int dx, int dy, int w, int h);
int m64_port_pattern(struct xddx *, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg);
int m64_port_expand(struct xddx *, int x, int y, int w, int h, const uint8_t *bits, unsigned stride,
                    uint32_t fg, uint32_t bg);
int m64_port_image(struct xddx *, int x, int y, int w, int h, const void *rows, unsigned stride, int rop);
int m64_port_cursor_image(struct xddx *, const uint8_t source[64 * 8], const uint8_t mask[64 * 8]);
int m64_port_cursor_colors(struct xddx *, uint32_t bg, uint32_t fg);
int m64_port_cursor_move(struct xddx *, int x, int y);
int m64_port_cursor_show(struct xddx *, bool);
int m64_port_dpms(struct xddx *, int mode);
int m64_port_blank(struct xddx *, bool);
int m64_port_palette(struct xddx *, unsigned first, unsigned count, const uint8_t *rgb);
/* After the kernel DRI1 module (drm.git mach64, mach64/mesa) used the engine:
 * the register restore of upstream ATIMach64Sync's NeedDRISync branch
 * (atimach64accel.c, compiled only with XF86DRI_DEVEL there), from the
 * driver's own NewHW context and with its MMIO-cache invalidation. The
 * caller has proved the DRM idle (DRM_MACH64_IDLE). */
int m64_port_dri_sync(struct xddx *);
const char *m64_port_fault(const struct xddx *);
void m64_port_fault_clear(struct xddx *);
#endif

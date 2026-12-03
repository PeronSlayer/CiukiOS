/* CiukiOS port boundary of the X.Org S3 ViRGE DDX (xf86-video-s3virge 1.10.4).
 * Private kernel interface, not a userspace or SDK ABI.
 * SPDX-License-Identifier: MIT
 *
 * Everything that programs the chip is the unmodified upstream driver under
 * ../upstream/src and the unmodified X server vgaHW module of
 * third_party/xorg-server-headers. The X server's role around the driver is
 * the shared xddx layer (src/kernel/drivers/video/xddx, xddx_port.h); this
 * file adds what is specific to the ViRGE driver: its descriptor, its limits
 * and its state report. The s3v_port_* names are this driver's instance of
 * the xddx interface (one private copy per driver object).
 *
 * Mappings the driver dereferences directly: the image transfer area (first
 * 32 KiB of the register aperture, BAR0 + 16 MiB, 64 KiB) and the cursor
 * image (the last 1024 bytes of the BAR0 video memory mapping). */
#ifndef CIUKI_S3V_PORT_H
#define CIUKI_S3V_PORT_H
#include "../../../src/kernel/drivers/video/xddx/include/xddx_port.h"

struct s3v_info {
    enum xddx_state state;
    uint16_t chipset;
    unsigned video_ram_kb;
    unsigned width, height, bpp, depth, pitch_bytes, clock_khz, refresh;
    bool accel;        /* S3VAccelInit registered primitives */
    bool solid_fill, pattern_fill, color_expand, image_write;
    bool hw_cursor;
    bool streams;      /* STREAMS processor required by this mode */
    uint32_t cursor_offset; /* S3V FBCursorOffset */
    unsigned scissor_bottom;
    unsigned engine_timeouts, retrace_timeouts, messages;
};
/* S3VProbe. -ENODEV when the PCI id is not in the upstream chipset table. */
int s3v_port_open(const struct xddx_pci *, const struct xddx_services *,
                  const struct xddx_option *, unsigned options, struct xddx **);
void s3v_port_info(const struct xddx *, struct s3v_info *);
/* Read-only: is `mode` in the default mode list and inside the limits the
 * driver gave xf86ValidateModes and S3VValidMode for this layout? vram_kb 0
 * skips the memory check (before the first PreInit probed it). */
int s3v_port_mode_valid(uint16_t device, const struct xddx_layout *, const struct xddx_mode *,
                        unsigned vram_kb);
int s3v_port_enter(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int s3v_port_leave(struct xddx *);
int s3v_port_close(struct xddx *);
void s3v_port_destroy(struct xddx *);
int s3v_port_sync(struct xddx *);
/* Retained physical DRI owner only: full GPU/DMA idle has been proved and
 * client aliases revoked. Calls upstream directly; caller must prove full
 * idle/posted-write completion again before CPU hand-back. No lease here. */
int s3v_port_restore2d(struct xddx *);
/* Trio3D uses a constant hardware image seed and disjoint engine copies
 * when upstream withholds its direct solid-fill hook. */
int s3v_port_fill(struct xddx *, int x, int y, int w, int h, uint32_t pixel);
int s3v_port_copy(struct xddx *, int sx, int sy, int dx, int dy, int w, int h);
int s3v_port_pattern(struct xddx *, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg);
int s3v_port_expand(struct xddx *, int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg);
/* rop other than GXcopy (upstream ImageWriteFlags has NO_GXCOPY: plain
 * copies go to the linear framebuffer). */
int s3v_port_image(struct xddx *, int x, int y, int w, int h, const void *rows, unsigned stride, int rop);
int s3v_port_cursor_image(struct xddx *, const uint8_t source[64 * 8], const uint8_t mask[64 * 8]);
int s3v_port_cursor_colors(struct xddx *, uint32_t bg, uint32_t fg);
int s3v_port_cursor_move(struct xddx *, int x, int y);
int s3v_port_cursor_show(struct xddx *, bool);
int s3v_port_dpms(struct xddx *, int mode);
int s3v_port_blank(struct xddx *, bool);
int s3v_port_palette(struct xddx *, unsigned first, unsigned count, const uint8_t *rgb);
const char *s3v_port_fault(const struct xddx *);
void s3v_port_fault_clear(struct xddx *);
/* Owner-admitted linear VRAM rows and upstream display-start programming. */
int s3v_port_resident_rows(struct xddx *, unsigned rows);
int s3v_port_adjust_frame(struct xddx *, unsigned row);
int s3v_port_wait_vblank(struct xddx *);
void s3v_port_home(struct xddx *); /* register-only, no wait, panic-safe */
#endif

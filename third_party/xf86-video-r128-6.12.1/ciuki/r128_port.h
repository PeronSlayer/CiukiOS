/* Private kernel boundary, no userspace ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_R128_PORT_H
#define CIUKI_R128_PORT_H
#include "../../../src/kernel/drivers/video/xddx/include/xddx_port.h"
#define R128_PORT_TAIL_BYTES 16384u
struct r128_port_info {
    enum xddx_state state;
    unsigned width,height,bpp,pitch_bytes,video_ram_kb,cursor_offset;
    /* fx-e500cursor round 2: info->FB + cursor_offset + fbOffset of the
     * first CRTC, where r128_crtc_load_cursor_image stores 1 KiB
     * (r128_cursor.c), and the bytes from there to the end of the last
     * CRTC's image (cursor_offset + c * 1 KiB, R128CursorInit). */
    const volatile void *cursor_image;
    unsigned cursor_bytes;
    bool accel,hw_cursor,scanout_kept;
    unsigned engine_timeouts,retrace_timeouts;
};
int r128_port_open(const struct xddx_pci *, const struct xddx_services *,const struct xddx_option *,unsigned,struct xddx **);
int r128_port_mode_valid(uint16_t,const struct xddx_layout *,const struct xddx_mode *,unsigned);
int r128_port_attach(struct xddx *,const struct xddx_layout *,const struct xddx_mode *);
int r128_port_enter(struct xddx *,const struct xddx_layout *,const struct xddx_mode *);
void r128_port_info(const struct xddx *,struct r128_port_info *);
int r128_port_leave(struct xddx *);
int r128_port_close(struct xddx *);
void r128_port_destroy(struct xddx *);
const char *r128_port_fault(const struct xddx *);
void r128_port_fault_clear(struct xddx *);
int r128_port_sync(struct xddx *);
int r128_port_fill(struct xddx *, int x, int y, int w, int h, uint32_t pixel);
int r128_port_copy(struct xddx *, int sx, int sy, int dx, int dy, int w, int h);
int r128_port_pattern(struct xddx *, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg);
int r128_port_expand(struct xddx *, int x, int y, int w, int h, const uint8_t *bits, unsigned stride,
                     uint32_t fg, uint32_t bg);
int r128_port_cursor_image(struct xddx *, const uint8_t source[64 * 8], const uint8_t mask[64 * 8]);
int r128_port_cursor_colors(struct xddx *, uint32_t bg, uint32_t fg);
int r128_port_cursor_move(struct xddx *, int x, int y);
int r128_port_cursor_show(struct xddx *, bool);
int r128_port_dpms(struct xddx *, int mode);
int r128_port_blank(struct xddx *, bool);
int r128_port_palette(struct xddx *, unsigned first, unsigned count, const uint8_t *rgb);
int r128_port_reclaim(struct xddx *);
int r128_port_wait_vblank(struct xddx *);
#endif

int r128_port_resident_rows(struct xddx *,unsigned);
int r128_port_adjust_frame(struct xddx *,unsigned);

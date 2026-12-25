/* Private SiS DDX boundary. SPDX-License-Identifier: MIT */
#ifndef CIUKI_SIS_PORT_H
#define CIUKI_SIS_PORT_H
#include "../../../src/kernel/drivers/video/xddx/include/xddx_port.h"

struct sis_info {
    enum xddx_state state;
    unsigned vram_bytes, width, height, pitch_bytes, bpp;
    uint32_t queue_offset, queue_bytes, cursor_offset, scratch_first;
    uint32_t bridge_flags, bridge_flags2;
    unsigned engine_timeouts, retrace_timeouts, bios_bytes;
    bool accel, cursor;
};
void sis_port_subsystem(struct xddx *,uint16_t,uint16_t);
void sis_port_info(const struct xddx *, struct sis_info *);
int sis_port_open(const struct xddx_pci *, const struct xddx_services *,
                  const struct xddx_option *, unsigned options, struct xddx **);
/* Read-only: is `mode` in the default mode list and inside the limits the
 * driver gave xf86ValidateModes and SISValidMode for this layout? vram_kb 0
 * skips the memory check (before the first PreInit probed it). */
int sis_port_mode_valid(uint16_t device, const struct xddx_layout *, const struct xddx_mode *,
                        unsigned vram_kb);
int sis_port_enter(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int sis_port_leave(struct xddx *);
int sis_port_close(struct xddx *);
void sis_port_destroy(struct xddx *);
int sis_port_lend(struct xddx *, bool take);
/* fx-sis315: appends whole 128-bit groups of a verified 3D stream to the shared
 * VRAM command queue (315/330 family only). 0, -22, -16 (busy/lent), -95, -5. */
int sis_port_queue3d(struct xddx *, const uint32_t *words, unsigned count);
/* fx-sis315win: the 3D session's plane copy, upstream's EXA copy sequence for the
 * 315/330 (sis310_accel.c SiSPrepareCopy, then SiSCopy per rectangle) through the
 * same VRAM queue; src/dst are video-memory offsets (exaGetPixmapOffset + FBOFFSET),
 * rect[i] = {sx, sy, dx, dy, w, h}, at most 32, source and destination bytes
 * disjoint. No sync. 0, -22, -16 (busy/lent), -95 (not a 315/330 VRAM queue), -5. */
int sis_port_copy3d(struct xddx *, uint32_t src, uint32_t src_pitch, uint32_t dst, uint32_t dst_pitch,
                    unsigned bpp, const uint32_t (*rect)[6], unsigned count);
int sis_port_wait_vblank(struct xddx *);
int sis_port_sync(struct xddx *);
int sis_port_resident_rows(struct xddx *,unsigned rows);
int sis_port_adjust_frame(struct xddx *,unsigned row);
void sis_port_scanout_home(struct xddx *);
int sis_port_fill(struct xddx *, int x, int y, int w, int h, uint32_t pixel);
int sis_port_copy(struct xddx *, int sx, int sy, int dx, int dy, int w, int h);
int sis_port_pattern(struct xddx *, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg);
int sis_port_expand(struct xddx *, int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg);
/* rop other than GXcopy (upstream ImageWriteFlags has NO_GXCOPY: plain
 * copies go to the linear framebuffer). */
int sis_port_image(struct xddx *, int x, int y, int w, int h, const void *rows, unsigned stride, int rop);
int sis_port_cursor_image(struct xddx *, const uint8_t source[64 * 8], const uint8_t mask[64 * 8]);
int sis_port_cursor_colors(struct xddx *, uint32_t bg, uint32_t fg);
int sis_port_cursor_move(struct xddx *, int x, int y);
int sis_port_cursor_show(struct xddx *, bool);
int sis_port_dpms(struct xddx *, int mode);
int sis_port_blank(struct xddx *, bool);
int sis_port_palette(struct xddx *, unsigned first, unsigned count, const uint8_t *rgb);
const char *sis_port_fault(const struct xddx *);
void sis_port_fault_clear(struct xddx *);
#endif

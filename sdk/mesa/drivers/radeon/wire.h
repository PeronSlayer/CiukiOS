/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5): the copied control record of the radeon DRI1 port, shared
 * by the Mesa adapter (sdk/mesa/drivers/radeon) and the kernel verifier
 * (src/kernel/drivers/video/radeon2d/mesa). Fixed width, no pointers: every
 * pointer of a Linux drm_radeon_* ioctl record becomes inline payload. */
#ifndef CM_RADEON_WIRE_H
#define CM_RADEON_WIRE_H
#include <stdint.h>
#define CM_RADEON_DRIVER_ID 7u
#define CM_RADEON_WIRE_VERSION 1u
/* Private command: copy payload into the client GART heap at argument[0]. */
#define CM_RADEON_GART_WRITE 0x100u
#define CM_RADEON_BOXES 12u /* RADEON_NR_SAREA_CLIPRECTS */
/* Largest payload: a 64 KiB command buffer, a 64 KiB texture slice or a
 * GART heap range; the DRM control record bound is 320 KiB. */
#define CM_RADEON_PAYLOAD_MAX 65536u
struct cm_radeon_box { uint16_t x1, y1, x2, y2; };
struct cm_radeon_wire {
    uint32_t version;
    uint32_t argument[10];
    uint32_t nbox;
    struct cm_radeon_box boxes[CM_RADEON_BOXES];
    uint32_t payload_bytes;
    /* payload_bytes bytes follow. */
};
/* Argument use per command (DRM_RADEON_* numbers of radeon_drm.h):
 *  CMDBUF    payload = command buffer; boxes = cmdbuf cliprects
 *  CLEAR     argument[0..4] = flags, clear_color, clear_depth, color_mask,
 *            depth_mask; boxes = SAREA boxes; payload = nbox depth rects
 *  SWAP      boxes = SAREA boxes
 *  TEXTURE   argument[0..4] = offset, pitch, format, width, height;
 *            argument[5..8] = image x, y, width, height; payload = data
 *  STIPPLE   payload = 32 words
 *  GETPARAM  argument[0] = param
 *  SETPARAM  argument[0] = param, argument[1..2] = value (low, high)
 *  ALLOC     argument[0..2] = region, alignment, size
 *  FREE      argument[0..1] = region, region_offset
 *  IRQ_WAIT  argument[0] = irq_seq
 *  IRQ_EMIT, CP_IDLE: nothing
 *  CM_RADEON_GART_WRITE argument[0] = heap offset; payload = bytes
 * Results (render3d args): sequence_lo/hi, ordinal_lo/hi = completed
 * scratch 0..3 (last frame, dispatch, clear, software interrupt);
 * pitch = the command's value (parameter, region offset, irq sequence).
 * fx-legacydrm round 5 (asynchronous CP): the kernel also copies the record
 * header back (Linux drm_ioctl's _IOWR copy, drm_driver.control_out) with
 * argument[5..7] = the module's SAREA last_frame, last_dispatch, last_clear
 * (what it dispatched; the scratch registers are what the hardware
 * completed) and argument[9] = CM_RADEON_REPLY_SAREA. TEXTURE's inputs in
 * argument[5..8] are not read back by the client. A record without the
 * marker (an older kernel) means a synchronous transport: SAREA = scratch. */
#define CM_RADEON_REPLY_SAREA 0x53415245u /* "SARE" */
_Static_assert(sizeof(struct cm_radeon_box) == 8, "drm_clip_rect layout");
_Static_assert(sizeof(struct cm_radeon_wire) == 148, "pointer-free wire layout");
#endif

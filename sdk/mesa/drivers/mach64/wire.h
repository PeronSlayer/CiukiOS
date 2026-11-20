/* SPDX-License-Identifier: MIT
 * Private copied control record of the Mach64 port. The original SAREA
 * (drm_mach64_sarea_t) holds fixed-width values and no pointers; the Linux
 * ioctl records that carry client pointers (drm_mach64_vertex_t.buf,
 * drm_mach64_blit_t.buf, drm_mach64_getparam_t.value) never cross this
 * wire: their payload follows the fixed header instead. */
#ifndef CM_MACH64_WIRE_H
#define CM_MACH64_WIRE_H
#include <stdint.h>
/* struct drm_clip_rect, drm_tex_region: libdrm drm.h for the client, the
 * port's Linux service header (include/drm.h) in the kernel. */
#ifndef CIUKI_MACH64_LINUX_H
#include "drm.h"
#endif
#include "../../../../third_party/linux-dri1-drm/mach64/mach64_drm.h"
#define CM_MACH64_DRIVER_ID 8u
#define CM_MACH64_WIRE_VERSION 1u
/* One original DMA buffer (mach64_drm.h MACH64_BUFFER_SIZE). */
#define CM_MACH64_BUFFER_BYTES 16384u
/* argument[] per command:
 *   DRM_MACH64_VERTEX   prim, used, discard            payload: used bytes
 *   DRM_MACH64_BLIT     pitch, offset, format, x, y, width, height
 *                                                      payload: blit texels
 *   DRM_MACH64_CLEAR    flags, x, y, w, h, clear_color, clear_depth
 *   DRM_MACH64_GETPARAM param                          result: sequence_lo
 *   DRM_MACH64_SWAP, _IDLE, _FLUSH, _RESET: none. */
struct cm_mach64_wire {
    uint32_t version;
    uint32_t argument[8];
    uint32_t payload_bytes;
    drm_mach64_sarea_t state;
    /* payload_bytes bytes follow the fixed header. */
};
_Static_assert(sizeof(unsigned int)==4, "DRI1 state words");
_Static_assert(sizeof(drm_mach64_sarea_t)==1208, "pointer-free DRI1 state layout");
_Static_assert(sizeof(struct cm_mach64_wire)%4==0, "payload dword alignment");
#endif

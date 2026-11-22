/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5): exchange of one radeon wire record. Kernel results come
 * back in the render3d arguments and are stored over argument[0..4] of the
 * caller's record (a client-local convention; the kernel never reads them).
 * The two private span commands become CIUKI_DRM_READ/UPLOAD transfers. */
#include "driver.h"
#include "wire.h"
#include "radeon_wire.h"
#include <string.h>

int cm_radeon_wire_control(void *opaque, cm_exchange exchange, unsigned command, void *data, size_t bytes)
{
    if (!data) return -22;
    if (command == CM_RADEON_SPAN_READ || command == CM_RADEON_SPAN_WRITE) {
        struct cm_radeon_span *s = data;
        if (bytes != sizeof(*s) || !s->data || !s->bytes || s->bytes > 262144u) return -22;
        struct ciuki_w32_render3d_args a = {.kind = command == CM_RADEON_SPAN_READ ? CIUKI_DRM_READ : CIUKI_DRM_UPLOAD,
            .resource = s->at, .format = s->plane, .bytes = s->bytes};
        return exchange(opaque, &a, s->data);
    }
    if (bytes < sizeof(struct cm_radeon_wire) || bytes > sizeof(struct cm_radeon_wire) + CM_RADEON_PAYLOAD_MAX)
        return -22;
    struct cm_radeon_wire *w = data;
    if (w->version != CM_RADEON_WIRE_VERSION || w->payload_bytes != bytes - sizeof(*w)) return -22;
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_CONTROL, .resource = command, .bytes = (uint32_t)bytes};
#if UINTPTR_MAX <= 0xffffffffu
    /* fx-q3cpu round 5 (lead decision 2026-11-21 23:40 item 1): a 32-bit
     * client sends CIUKI_DRM_CONTROL_REF (ciuki_drm_ioctl_ref): the header
     * as the argument, the payload as the data range, copied once by the
     * kernel where upstream copies it (radeon_mesa_control_ref). A 64-bit
     * host model keeps the inline CONTROL record. */
    struct ciuki_drm_ioctl_ref r = {(uint32_t)(uintptr_t)w, sizeof(*w),
                                    w->payload_bytes ? (uint32_t)(uintptr_t)(w + 1) : 0, w->payload_bytes};
    a.kind = CIUKI_DRM_CONTROL_REF;
    a.bytes = sizeof(r);
    int e = exchange(opaque, &a, &r);
#else
    int e = exchange(opaque, &a, data);
#endif
    if (!e) {
        w->argument[0] = a.sequence_lo;
        w->argument[1] = a.sequence_hi;
        w->argument[2] = a.ordinal_lo;
        w->argument[3] = a.ordinal_hi;
        w->argument[4] = a.pitch;
    }
    return e;
}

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
    int e = exchange(opaque, &a, data);
    if (!e) {
        w->argument[0] = a.sequence_lo;
        w->argument[1] = a.sequence_hi;
        w->argument[2] = a.ordinal_lo;
        w->argument[3] = a.ordinal_hi;
        w->argument[4] = a.pitch;
    }
    return e;
}

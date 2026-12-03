/* SPDX-License-Identifier: MIT
 * fx-r300 round 3: the CG_FAMILY_R300 entry of the Gallium module's device
 * registry (sdk/gallium/drm_wire.c cm_drivers[], fx-gpuplat round 2) and
 * its CONTROL_REF wire with 32-bit user addresses, as on CiukiOS: built
 * -m32 with drm_wire.c alone by tests/host/test_gallium_r300.py (the 64-bit
 * host module cannot carry a caller address above 4 GiB through the wire,
 * gallium_r300_seam.c). The request is the radeon winsys' own
 * DRM_IOCTL_RADEON_INFO (libdrm 2.4.110 radeon_drm.h), whose argument the
 * kernel copies once (abi.h ciuki_drm_ioctl_ref). */
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "ciuki_gallium.h"
#include "driver.h"

_Static_assert(sizeof(void *) == 4, "the wire check runs with 32-bit user addresses (-m32)");

/* libdrm 2.4.110 include/drm/radeon_drm.h: struct drm_radeon_info and
 * DRM_IOCTL_RADEON_INFO = DRM_IOWR(DRM_COMMAND_BASE + DRM_RADEON_INFO, ...),
 * DRM_COMMAND_BASE 0x40, DRM_RADEON_INFO 0x27, type 'd' (drm.h). Restated
 * because drm.h's Linux branch and abi.h's CiukiOS definitions cannot share
 * this unit; the value is checked against the header by the Python test. */
struct radeon_info_arg {
    uint32_t request, pad;
    uint64_t value;
};
#define RADEON_INFO_REQUEST ((3u << 30) | ((uint32_t)sizeof(struct radeon_info_arg) << 16) | ('d' << 8) | 0x67u)

static struct {
    unsigned calls;
    struct ciuki_w32_render3d_args a;
    struct ciuki_drm_ioctl_ref ref;
} seen;
/* This wire-only fixture owns no descriptors or mappings. Verify callback
 * registration/refusal; the real retained-map path has a native fixture. */
int cg_drm_retire(void *opaque) { assert(opaque == &seen); return -EBUSY; }

static int exchange(void *opaque, struct ciuki_w32_render3d_args *a, void *data) {
    seen.calls++;
    seen.a = *a;
    if (a->bytes == sizeof(seen.ref) && data)
        memcpy(&seen.ref, data, sizeof(seen.ref));
    return opaque == &seen ? 0 : -EIO;
}

int main(void) {
    const struct cm_driver *r300 = NULL;
    unsigned n = 0;
    for (; cm_drivers[n]; n++)
        if (cm_drivers[n]->id == CG_FAMILY_R300) {
            assert(!r300); /* one entry per family */
            r300 = cm_drivers[n];
        }
    assert(r300 && r300->buffer_objects == 1 && r300->wire_control && !r300->create);
    assert(r300->retire && r300->retire(&seen) == -EBUSY);
    struct radeon_info_arg q = {.request = 0 /* RADEON_INFO_DEVICE_ID */};
    int e = r300->wire_control(&seen, exchange, RADEON_INFO_REQUEST, &q, sizeof(q));
    assert(e == 0 && seen.calls == 1);
    assert(seen.a.kind == CIUKI_DRM_CONTROL_REF && seen.a.resource == RADEON_INFO_REQUEST &&
           seen.a.bytes == sizeof(struct ciuki_drm_ioctl_ref));
    assert(seen.ref.argument_address == (uint32_t)(uintptr_t)&q && seen.ref.argument_bytes == sizeof(q) &&
           seen.ref.data_address == 0 && seen.ref.data_bytes == 0);
    /* The argument must be exactly _IOC_SIZE(request) bytes, never NULL. */
    assert(r300->wire_control(&seen, exchange, RADEON_INFO_REQUEST, &q, sizeof(q) - 4) == -EINVAL);
    assert(r300->wire_control(&seen, exchange, RADEON_INFO_REQUEST, NULL, sizeof(q)) == -EINVAL);
    assert(seen.calls == 1);
    printf("PASS wire: cm_drivers[] (%u entries) has one CG_FAMILY_R300 buffer-object driver whose CONTROL_REF "
           "carries DRM_IOCTL_RADEON_INFO 0x%08x with its 32-bit argument address; bad sizes refused\n",
           n, RADEON_INFO_REQUEST);
    return 0;
}

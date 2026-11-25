/* SPDX-License-Identifier: MIT
 * fx-r300 round 3: the r300 family reached through the Gallium module's
 * device seam (fx-gpuplat round 2: sdk/mesa/device.c compiled into the
 * module, the CONTROL_REF wire of sdk/gallium/drm_wire.c, the family
 * registry of sdk/gallium/families.c), as opengl32 opens a device:
 * cm_device_open on a lease whose kernel layout names CG_FAMILY_R300, then
 * cm_device_context. Kept in its own unit: abi.h (through device.h) defines
 * the CiukiOS O_* and PROT_* values, which cannot share a unit with the host
 * C library's <sys/mman.h> (gallium_libdrm_device.c does the same).
 *
 * On the 64-bit host the wire names the caller's memory by a 32-bit
 * address and refuses an argument above 4 GiB with -EFAULT before the
 * transport (drm_wire.c header), so the screen is refused boundedly here;
 * the wire itself is checked with 32-bit addresses by gallium_r300_wire.c
 * (-m32), and the triangle of gallium_r300_test.c reaches the scripted
 * device through display.ioctl directly. */
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "device.h"
#include "ciuki_gallium.h"

struct seam {
    uint32_t driver; /* the family number the kernel layout reports */
    unsigned query, open, close, control_ref, other;
};

static int transport(void *opaque, struct ciuki_w32_render3d_args *a, void *data) {
    struct seam *s = opaque;
    switch (a->kind) {
    case CIUKI_DRM_QUERY:
    case CIUKI_DRM_OPEN: {
        if (a->bytes != sizeof(struct ciuki_drm_info) || !data)
            return -EINVAL;
        a->kind == CIUKI_DRM_OPEN ? s->open++ : s->query++;
        /* A buffer-object layout (gpu-platform-complete.md 7.2): no card
         * heap, texture heap, AGP heap or aperture. */
        struct ciuki_drm_info *i = data;
        memset(i, 0, sizeof(*i));
        i->version = CIUKI_DRM_VERSION;
        i->driver = s->driver;
        i->generation = a->generation;
        i->width = a->width;
        i->height = a->height;
        i->color_bits = a->format;
        i->depth_bits = a->levels;
        return 0;
    }
    case CIUKI_DRM_CLOSE: s->close++; return 0;
    case CIUKI_DRM_CONTROL_REF: s->control_ref++; return -EIO;
    default: s->other++; return -EINVAL;
    }
}

int r300_seam_case(void) {
    struct seam s;
    memset(&s, 0, sizeof(s));
    s.driver = CG_FAMILY_R300;
    const struct ciuki_w32_render3d_args lease = {.action = CIUKI_R3D_DRM, .token = 4, .generation = 7, .width = 64,
                                                  .height = 32, .format = 32, .levels = 24};
    /* device.c admits a layout without heaps only for a registered
     * buffer-object driver (cm_drivers[] of drm_wire.c); a classic or an
     * unknown family number is refused. */
    struct cm_device *d = cm_device_open(transport, &s, &lease);
    assert(d && s.open == 1);
    assert(cm_device_info(d)->driver == CG_FAMILY_R300);
    struct cm_context *c = cm_device_context(d, NULL, 1, 0, 8);
    printf("  seam: cm_device_open on a CG_FAMILY_R300 buffer-object layout: open %u; context %s, CONTROL_REF "
           "reaching the transport %u (64-bit host: the wire refuses arguments above 4 GiB)\n",
           s.open, c ? "created" : "refused", s.control_ref);
    assert(!c);
    cm_device_close(d);
    assert(s.close == 1 && s.other == 0);
    /* The same heap-less layout under a classic family number (1-10, the DRI1
     * ports) or an unregistered one is refused: the admission above came
     * from the r300 entry's buffer_objects flag. */
    const uint32_t refused[] = {1u, 10u, CG_FAMILY_NV30 + 100u};
    for (unsigned i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        struct seam t;
        memset(&t, 0, sizeof(t));
        t.driver = refused[i];
        assert(!cm_device_open(transport, &t, &lease));
        assert(t.open == 1 && t.close == 1 && t.control_ref == 0);
    }
    printf("PASS seam: the module's device registry serves CG_FAMILY_R300 as a buffer-object family and "
           "hands its contexts to the r300 family; bounded refusal on the 64-bit host wire\n");
    return 0;
}

/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 2: the device-adapter calls of the libdrm personality's
 * end-to-end test (gallium_libdrm_test.c), kept in their own unit: abi.h
 * (through sdk/mesa/device.h) defines the CiukiOS O_*, PROT_* and _SC_*
 * values, which cannot share a unit with the host C library's <unistd.h>.
 * As opengl32 (sdk/win32/opengl32/mesa.c) does: cm_device_open or
 * cm_device_probe on a lease, cm_device_context, cm_device_close. */
#include "device.h"
#include <stddef.h>
#include "tests/host/gallium_libdrm_test.h"

/* The frontend's cm_create (sdk/gallium/frontend.c) is not linked: the
 * device adapter hands it the context's display, which a hardware family's
 * screen_create opens with cg_drm_open; the test keeps that display. */
static struct cm_display displays[8];
static unsigned creates;
struct cm_context *cm_create(const struct cm_display *display, struct cm_context *share)
{
    (void)share;
    if (creates >= 8) return NULL;
    displays[creates] = *display;
    return (struct cm_context *)&displays[creates++];
}

struct cm_device *t_device_open(int probe)
{
    const struct ciuki_w32_render3d_args lease = { .action = CIUKI_R3D_DRM, .token = 4, .generation = 7, .width = 640,
                                                   .height = 480, .format = 32, .levels = 24 };
    return probe ? cm_device_probe(kernel_transport, NULL, &lease) : cm_device_open(kernel_transport, NULL, &lease);
}

uint32_t t_device_driver(const struct cm_device *d) { return cm_device_info(d) ? cm_device_info(d)->driver : 0; }

const struct cm_display *t_device_context(struct cm_device *d, int double_buffer, unsigned alpha, unsigned stencil)
{
    struct cm_context *c = cm_device_context(d, NULL, double_buffer, alpha, stencil);
    return c ? (const struct cm_display *)c : NULL;
}

void t_device_close(struct cm_device *d) { cm_device_close(d); }

int t_device_window_present(const struct cm_device *d) { return cm_device_window_present(d); }
int t_device_present_window(struct cm_device *d, unsigned plane)
{
    unsigned out[4];
    return cm_device_present_window(d, plane, out);
}

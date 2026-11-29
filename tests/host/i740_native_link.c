/* SPDX-License-Identifier: MIT
 * fx-i740 round 6: a native CiukiOS program over the Intel740 module object
 * (sdk/mesa-historical/i740/build.py build_native: ciuki-i740.o), as
 * tests/host/gallium_native_link.c is for the Gallium module. It opens the
 * DRM family through the native device path the desktop uses
 * (apps/desktop/anim3d_mesa.c: /dev/dri/card0, ciuki_devctl W32_RENDER3D),
 * creates a context on the copied device (sdk/mesa/device.c, whose native
 * branch maps the sparse AGP image with mmap/mprotect), clears and presents.
 * Built by tests/host/test_i740_3d.py with the installed SDK's ciuki-cc
 * (static, --no-undefined, --gc-sections) to prove the module object links
 * against the SDK's C library alone and to measure what it adds to a
 * program; it runs on CiukiOS with a lease (argv: token generation), not on
 * the host. CIUKI_I740_LINK_BASELINE builds the same program without the
 * module. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <ciuki/audio.h>   /* ciuki_devctl */
#include "device.h"

#define W 640u
#define H 480u

#ifndef CIUKI_I740_LINK_BASELINE
static int fd = -1;
static int exchange(void *opaque, struct ciuki_w32_render3d_args *a, void *data)
{
    (void)opaque;
    if (fd < 0) {
        fd = open("/dev/dri/card0", O_RDWR);
        if (fd < 0) return errno ? -errno : -ENODEV;
    }
    a->header = (struct ciuki_w32_header){1, sizeof(*a), W32_RENDER3D, 0};
    a->action = CIUKI_R3D_DRM;
    a->address = (uint32_t)(uintptr_t)data;
    a->result = a->error = 0;
    if (ciuki_devctl(fd, W32_RENDER3D, a, sizeof(*a)) < 0) return errno ? -errno : -EIO;
    return a->error ? -(int)a->error : a->result ? 0 : -EIO;
}
#endif

int main(int argc, char **argv)
{
#ifdef CIUKI_I740_LINK_BASELINE
    printf("baseline %d %u\n", argc, (unsigned)(argv != 0));
    return 0;
#else
    struct ciuki_w32_render3d_args a = {.token = argc > 2 ? (uint32_t)strtoul(argv[1], 0, 0) : 0,
                                        .generation = argc > 2 ? (uint32_t)strtoul(argv[2], 0, 0) : 0,
                                        .width = W, .height = H, .format = 16, .levels = 16};
    cm_platform_initialize();
    struct cm_device *device = cm_device_open(exchange, NULL, &a);
    if (!device) {
        printf("i740 module: no device (a lease of DRM family 19 is needed)\n");
        cm_platform_shutdown();
        return 1;
    }
    struct cm_context *c = cm_device_context(device, NULL, 1, 0, 0);
    int e = c && cm_make_current(c) ? 0 : -1;
    if (!e) {
        void (*clear_color)(float, float, float, float) =
            (void (*)(float, float, float, float))cm_get_proc("glClearColor");
        void (*clear)(unsigned) = (void (*)(unsigned))cm_get_proc("glClear");
        if (clear_color && clear) {
            clear_color(0.0f, 1.0f, 0.0f, 1.0f);
            clear(0x4000u); /* GL_COLOR_BUFFER_BIT */
            e = cm_swap(c);
        }
    }
    printf("i740 frame %d, AGP image %llu bytes backed\n", e, (unsigned long long)cm_device_agp_backed(device));
    cm_destroy(c);
    cm_device_close(device);
    cm_platform_shutdown();
    return e ? 3 : 0;
#endif
}

/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4: a native CiukiOS program that draws one frame with the
 * Gallium module's software family (softpipe into process memory) through
 * the cm_* boundary. Built by tests/host/test_gallium_profiles.py with the
 * installed SDK (ciuki-cc: static, --no-undefined, --gc-sections) to prove
 * the ciuki-i686 module object links against the SDK's C library alone and
 * to measure what it adds to a program; it runs on CiukiOS, not on the host.
 * CIUKI_GALLIUM_LINK_BASELINE builds the same program without the module. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "ciuki_mesa.h"

#define W 64u
#define H 48u
#define CG_FAMILY_SOFTPIPE 0x8001u

int main(void) {
    static uint32_t pixels[W * H];
#ifdef CIUKI_GALLIUM_LINK_BASELINE
    printf("baseline %u\n", (unsigned)sizeof(pixels));
    return 0;
#else
    struct cm_display d = {0};
    d.driver = CG_FAMILY_SOFTPIPE;
    d.width = W;
    d.height = H;
    d.color_bits = 32;
    d.depth_bits = 24;
    d.double_buffer = 1;
    d.color_pitch = W * 4u;
    d.framebuffer = (unsigned char *)pixels;
    d.framebuffer_bytes = sizeof(pixels);
    cm_platform_initialize();
    struct cm_context *c = cm_create(&d, NULL);
    if (!c || !cm_make_current(c))
        return 1;
    void (*clear_color)(float, float, float, float) = (void (*)(float, float, float, float))cm_get_proc("glClearColor");
    void (*clear)(unsigned) = (void (*)(unsigned))cm_get_proc("glClear");
    if (!clear_color || !clear)
        return 2;
    clear_color(0.0f, 1.0f, 0.0f, 1.0f);
    clear(0x4000u); /* GL_COLOR_BUFFER_BIT */
    int e = cm_swap(c);
    printf("softpipe frame %d pixel %08x\n", e, (unsigned)pixels[0]);
    cm_destroy(c);
    cm_platform_shutdown();
    return e ? 3 : 0;
#endif
}

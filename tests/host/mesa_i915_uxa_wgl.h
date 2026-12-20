/* SPDX-License-Identifier: GPL-2.0-only
 * fx-intelops round 4 (item 2): the seam between the two halves of the
 * Mesa/WGL-on-UXA harness. tests/host/mesa_i915_uxa_wgl_owner.c is the
 * kernel half (the production i915 owner with its X server, the module
 * and the GPU model; kernel headers), tests/host/mesa_i915_uxa_wgl_client.c
 * the Win32 process half (opengl32, gdi32, Mesa; Win32 headers). The two
 * header sets are not included together, so the records cross this seam
 * as opaque pointers and plain integers. */
#ifndef CIUKI_MESA_I915_UXA_WGL_H
#define CIUKI_MESA_I915_UXA_WGL_H
#include <stdint.h>

struct render3d_service;
struct fb_device;

/* The client's screen: the full-screen lease (lease_width x lease_height
 * at the front's origin, token/generation of the display lease) and the
 * 1024x768 desktop the window case places its window on. */
struct wgl_uxa_env {
    struct render3d_service *service;   /* the backend's attached service */
    const struct fb_device *fb;         /* fbdev's framebuffer: the server's published front */
    uint32_t token, generation;         /* the display lease the full-screen client holds */
    unsigned lease_width, lease_height, bpp;
    const char *family;                 /* the label of the PASS lines */
    /* fx-intelops round 5 (gen3): the 32-bit host build of the Gallium
     * module (sdk/gallium/build.py build_host_i686, family i915) that
     * opengl32's module selection loads for ciukigl-i915.dll; NULL on gen2
     * (the classic module serves family 15). */
    const char *gallium_module;
    /* The kernel half's oracle: the pixel the display planes scan out at
     * (x, y) of the front (through the fenced aperture). */
    uint32_t (*front_pixel)(unsigned x, unsigned y);
    /* Results for the kernel half's summary. */
    unsigned presents, window_frames, single_presents, maps, unmaps, aperture_pages;
    unsigned module_loads;              /* dlopen()s of the Gallium module */
    char module[32];                    /* gl_module_name() of the client's contexts */
};

/* The Win32 process: full-screen frames, the share group, the windowed
 * context and the single-buffered context, every swap presented through
 * the owner. 0 or a nonzero failure line number. */
int wgl_uxa_client(struct wgl_uxa_env *env);

#endif

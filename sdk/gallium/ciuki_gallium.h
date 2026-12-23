/* SPDX-License-Identifier: MIT
 * fx-gpuplat: the CiukiOS Gallium module's private family seam. Not an
 * installed SDK header. The module (sdk/gallium/build.py) implements the
 * same private cm_* boundary as the classic Mesa 7.11.2 library
 * (sdk/mesa/ciuki_mesa.h) on top of the Mesa 21.3.9 state tracker; one
 * cg_family per Gallium driver supplies the pipe_screen and the
 * presentation of a finished colour buffer. Contract:
 * docs/design/gpu-platform-complete.md, "Gallium integration". Lanes add a
 * family; they do not change this structure or the frontend. */
#ifndef CIUKI_GALLIUM_H
#define CIUKI_GALLIUM_H
#include <stdint.h>
#include "ciuki_mesa.h"

struct pipe_screen;
struct pipe_context;
struct pipe_resource;

/* Family numbers. Kernel-reported families use the private DRM registry
 * values of ciuki_drm_info.driver (1-10 are the classic ports). The Gallium
 * hardware lanes take the next numbers when their kernel modules register;
 * they are reserved here so the lanes never collide. The 0x8000 range is
 * for families the kernel never reports (sdk/mesa/device.c refuses unknown
 * numbers), selected by the front end itself. */
#define CG_FAMILY_R300     11u      /* fx-r300: r300.c */
#define CG_FAMILY_NV30     12u      /* fx-nv30: nv30 Gallium (sdk/gallium/nouveau/nv30_family.c) */
#define CG_FAMILY_SVGA     13u      /* fx-svga-gallium (reserved) */
#define CG_FAMILY_I915     14u      /* fx-i915, Gallium gen3 (915G/915GM/945G/945GM/945GME): i915.c */
#define CG_FAMILY_CHROME9  24u      /* fx-chromeh6 part 4: VIA Chrome9 HD (VX900, 1106:7122): chrome9.c */
#define CG_FAMILY_SOFTPIPE 0x8001u  /* softpipe on the CiukiOS software winsys */

/* The display memory a software family presents into (cm_display fields):
 * `framebuffer` + `front` is the first byte of the visible plane, rows are
 * `color_pitch` bytes apart, `framebuffer_bytes` bounds the whole image.
 * color_bits 32 is XRGB8888 (B,G,R,X bytes), 16 is RGB565: the formats of
 * CIUKI_PRESENT_XRGB8888 and CIUKI_PRESENT_RGB565. Row 0 is the top row. */

struct cg_family {
    uint32_t id;
    const char *name;
    /* A new pipe_screen for this display's device. The frontend keeps one
     * per (family, display.opaque) and destroys it with screen->destroy
     * after its last context. NULL: the family refuses this display. */
    struct pipe_screen *(*screen_create)(const struct cm_display *);
    /* Show `color`, a finished colour attachment of the context's drawable
     * (the back buffer on swap, the front buffer on finish), on the display.
     * pipe is the context that rendered it (already flushed). 0 or -errno;
     * an error is the context's sticky cm_cost.error. Software families
     * copy into the display memory above; hardware families blit into the
     * shared/scanout buffer object and ask the kernel to present it. */
    int (*present)(const struct cm_display *, struct pipe_screen *, struct pipe_context *,
                   struct pipe_resource *color);
    /* fx-gpunv A9: 1 when the family's kernel module answers
     * DRM_IOCTL_WAIT_VBLANK (cm_display.wait_vblank, CIUKI_DRM_WAIT_VBLANK)
     * for its lease: the frontend then offers WGL_EXT_swap_control and
     * schedules each swap as the DRI2 server and the family's DDX do
     * (frontend.c swap_wait). 0: no swap control from this module. */
    int vblank;
    /* fx-chromeh6 part 6: 1 for VIA Chrome9, whose upstream tree answers a
     * mutable depth TexImage proxy at level 0 for that level only
     * (mesa-st-depth-preflight.patch): the frontend installs
     * st_TestProxyTexImage_depth_level0 (Mesa 21.3.9 core patch 0007) in
     * each new context. 0: st_TestProxyTexImage as upstream Mesa. */
    int proxy_depth_level0;
};

extern const struct cg_family *const cg_families[];
extern const struct cg_family cg_softpipe_family;
extern const struct cg_family cg_r300_family; /* fx-r300: r300.c */
extern const struct cg_family cg_svga_family; /* fx-svga round 2 (svga.c) */
extern const struct cg_family cg_i915_family; /* fx-i915 round 4 (i915.c) */
/* fx-nv30: GeForce FX / GeForce 6 (sdk/gallium/nouveau/nv30_family.c). */
extern const struct cg_family cg_nv30_family;
/* fx-chromeh6 part 4: VIA Chrome9 HD (chrome9.c). */
extern const struct cg_family cg_chrome9_family;

/* The software winsys (winsys_sw.c): display targets in process memory; its
 * displaytarget_display copies into the cm_display passed as the context
 * private (the frontend passes the context's display). */
struct sw_winsys *cg_sw_winsys_create(void);
/* Bytes the software winsys copied into display memory since creation. */
uint64_t cg_sw_winsys_presented(const struct sw_winsys *);
#endif

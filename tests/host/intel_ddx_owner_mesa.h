/* SPDX-License-Identifier: MIT
 * fx-intelops round 6 item D: one Mesa 7.11.2 i810 frame over the live i810
 * DRM module (intel_ddx_owner_mesa.c). */
#ifndef INTEL_DDX_OWNER_MESA_H
#define INTEL_DDX_OWNER_MESA_H
struct i810_mesa_module;
struct i810_mesa_module_screen;
struct intel_owner_mesa_stats {
    unsigned ioctls, uploads, spans, submissions, depth_bits, gl_error;
    int swap, cost_error;
    unsigned glx_ops[13];
    int glx_error;
    unsigned rollbacks, exits;
};
/* Creates a double-buffered RGB565/Z16 Mesa i810 context on the published
 * screen, clears colour (red) and depth, finishes and swaps; run() executes
 * the ring after each module call. 0, or -1 when the context or its client
 * images could not be created. */
int intel_owner_mesa_frame(struct i810_mesa_module *, const struct i810_mesa_module_screen *, void (*run)(void),
                           struct intel_owner_mesa_stats *);
struct ciuki_w32_render3d_args;
int intel_owner_mesa_device_frame(int (*)(void *,struct ciuki_w32_render3d_args *,void *),void *);
#endif

/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4: opengl32's GL module selection (lead decision D1,
 * docs/design/gpu-platform-complete.md 7.2 and 13.3). One module serves a
 * process: the classic Mesa 7.11.2 core linked into opengl32.dll (the
 * families 1-10 of the kernel's DRM registry, and every software context),
 * or one Gallium PE DLL loaded by name for a Gallium family (CG_FAMILY_*,
 * sdk/gallium/ciuki_gallium.h), the way the Windows OpenGL runtime loads the
 * ICD its display driver names. Both implement the same private cm_*
 * boundary (sdk/mesa/ciuki_mesa.h, device.h); mesa.c reaches whichever is
 * selected through the renames below, included after device.h. */
#ifndef CIUKI_WGL_MODULE_H
#define CIUKI_WGL_MODULE_H
#include <stdint.h>
#include "../../mesa/device.h"

/* Gallium family numbers (sdk/gallium/ciuki_gallium.h; kernel-reported
 * ciuki_drm_info.driver values 11-14, softpipe never reported). */
#define GL_MODULE_FAMILY_R300 11u
#define GL_MODULE_FAMILY_NV30 12u
#define GL_MODULE_FAMILY_SVGA 13u
#define GL_MODULE_FAMILY_I915 14u
#define GL_MODULE_FAMILY_SOFTPIPE 0x8001u

/* The DLL that serves a Gallium family ("ciukigl-r300.dll", ...), NULL for
 * the classic families and unknown numbers. */
const char *gl_module_dll(uint32_t family);
/* Selects the module for `family` for the rest of the process: 1 when it is
 * now (or already was) the selected one; 0 when its DLL cannot be loaded or
 * lacks a boundary function (nothing changes; the caller keeps the software
 * provider, and the refusal is recorded once); -1 when the process already
 * uses another module (one module per process: mesa_dispatch.inc caches
 * entry points). Families 0-10 select the classic module. */
int gl_module_select(uint32_t family);
/* Nonzero once a module serves the process. */
int gl_module_selected(void);
/* The selected module's name ("classic" before any selection). */
const char *gl_module_name(void);
/* Lead decision D4: softpipe joins the software GL provider, selectable.
 * The faster fixed-function provider stays the default; the environment
 * variable CIUKI_GL_SOFTWARE=softpipe selects softpipe for contexts that
 * have no hardware lease. Read once per process. */
int gl_module_software_softpipe(void);
/* The physical RAM softpipe needs (lead decision, round 5): 256 MB, less up
 * to 16 MB the firmware or a shared-memory display reserves (a 256 MB
 * machine reports 240-255 MB to GlobalMemoryStatus). */
#define GL_SOFTPIPE_MIN_PHYS (240ull << 20)

/* ---- the selected module's boundary (renames used by mesa.c) ---------- */
void gl_module_platform_initialize(void);
void gl_module_platform_shutdown(void);
struct cm_context *gl_module_create(const struct cm_display *, struct cm_context *);
void gl_module_destroy(struct cm_context *);
int gl_module_make_current(struct cm_context *);
int gl_module_swap(struct cm_context *);
int gl_module_finish(struct cm_context *);
int gl_module_swap_control(struct cm_context *);
int gl_module_set_swap_interval(struct cm_context *, int);
int gl_module_wait_swap(struct cm_context *);
void *gl_module_get_proc(const char *);
int gl_module_share(struct cm_context *, struct cm_context *);
void gl_module_error(unsigned);
void gl_module_get_cost(struct cm_context *, struct cm_cost *);
struct cm_device *gl_module_device_open(cm_exchange, void *, const struct ciuki_w32_render3d_args *);
struct cm_device *gl_module_device_probe(cm_exchange, void *, const struct ciuki_w32_render3d_args *);
void gl_module_device_close(struct cm_device *);
struct cm_context *gl_module_device_context(struct cm_device *, struct cm_context *, int, unsigned, unsigned);
int gl_module_device_present(struct cm_device *);
int gl_module_device_present_plane(struct cm_device *, unsigned);
int gl_module_device_present_window(struct cm_device *, unsigned, unsigned[4]);
int gl_module_device_lease_gamma(const struct cm_device *);
int gl_module_device_window_present(const struct cm_device *);
int gl_module_device_follow(struct cm_device *, const struct ciuki_w32_render3d_args *);
void gl_module_device_state(const struct cm_device *, struct cm_device_status *);
int gl_module_device_can_follow(const struct cm_device *);

#ifndef GL_MODULE_IMPLEMENTATION
#define cm_platform_initialize gl_module_platform_initialize
#define cm_platform_shutdown gl_module_platform_shutdown
#define cm_create gl_module_create
#define cm_destroy gl_module_destroy
#define cm_swap gl_module_swap
#define cm_finish gl_module_finish
#define cm_swap_control gl_module_swap_control
#define cm_set_swap_interval gl_module_set_swap_interval
#define cm_wait_swap gl_module_wait_swap
#define cm_share gl_module_share
#define cm_error gl_module_error
#define cm_get_cost gl_module_get_cost
#define cm_device_open gl_module_device_open
#define cm_device_probe gl_module_device_probe
#define cm_device_close gl_module_device_close
#define cm_device_context gl_module_device_context
#define cm_device_present gl_module_device_present
#define cm_device_present_plane gl_module_device_present_plane
#define cm_device_present_window gl_module_device_present_window
#define cm_device_lease_gamma gl_module_device_lease_gamma
#define cm_device_window_present gl_module_device_window_present
#define cm_device_follow gl_module_device_follow
#define cm_device_state gl_module_device_state
#define cm_device_can_follow gl_module_device_can_follow
#endif
#endif

/* SPDX-License-Identifier: MIT
 * The matching upstream client's layout assertions, also under i686 flags.
 * These private source records do not extend the public CiukiOS SDK ABI.
 */
#include <stddef.h>
#if defined(CHROME9_KERNEL_UAPI)
#include <drm/chrome9_drm.h>
#else
#include <drm-uapi/chrome9_drm.h>
#endif

_Static_assert(sizeof(struct drm_chrome9_draw_triangle_d16_rhw_run) == 128, "RHW run");
_Static_assert(sizeof(struct drm_chrome9_draw_triangle_d16_rhw_chain) == 128, "RHW chain");
_Static_assert(sizeof(struct drm_chrome9_draw_textured_triangle_batch) == 160, "textured batch");
_Static_assert(sizeof(struct drm_chrome9_draw_textured_triangle_run) == 160, "textured run");
_Static_assert(offsetof(struct drm_chrome9_draw_textured_triangle_run, vertices_ptr) == 128, "run pointer");
_Static_assert(sizeof(struct drm_chrome9_draw_textured_triangle_mip) == 176, "textured mip");
_Static_assert(offsetof(struct drm_chrome9_draw_textured_triangle_mip, vertices_ptr) == 144, "mip pointer");
_Static_assert(sizeof(struct drm_chrome9_copy_rect) == 96, "copy rectangle");
_Static_assert(sizeof(struct drm_chrome9_gem_create) == 24, "GEM create");
_Static_assert(sizeof(struct drm_chrome9_fragment_source) == 8, "fragment source");
_Static_assert(sizeof(struct drm_chrome9_fragment_destination) == 4, "fragment destination");
_Static_assert(sizeof(struct drm_chrome9_fragment_instruction) == 32, "fragment instruction");
_Static_assert(sizeof(struct drm_chrome9_fragment_vertex) == 152, "fragment vertex");
_Static_assert(sizeof(struct drm_chrome9_fragment_texture_state) == 176, "fragment texture");
_Static_assert(sizeof(struct drm_chrome9_draw_fragment_program) == 184, "fragment draw");
_Static_assert(sizeof(struct drm_chrome9_vertex_instruction) == 32, "vertex instruction");
_Static_assert(sizeof(struct drm_chrome9_draw_vertex_program) == 344, "vertex draw");
_Static_assert(sizeof(struct drm_chrome9_query) == 48, "query");

/* Fixed ioctl encodings are part of the userspace/kernel contract. */
_Static_assert(_IOC_SIZE(DRM_IOCTL_CHROME9_QUERY) == 48, "query ioctl size");
_Static_assert(_IOC_SIZE(DRM_IOCTL_CHROME9_GEM_CREATE) == 24, "GEM create ioctl size");

int main(void) { return 0; }

/* SPDX-License-Identifier: MIT
 * fx-chromeh6 part 4: Mesa 26.2.2 capability interfaces for the Chrome9
 * Gallium driver on the CiukiOS Gallium 21.3.9 core.
 *
 * Mesa 26.2.2 drivers fill pipe_screen.caps and pipe_screen.shader_caps[]
 * (src/gallium/include/pipe/p_screen.h of 26.2.2) and seed them with
 * u_init_pipe_screen_caps() (src/gallium/auxiliary/util/u_screen.c:41) and
 * tgsi_exec_init_shader_caps() (src/gallium/auxiliary/tgsi/tgsi_exec.h:436).
 * Mesa 21.3.9 instead queries get_param(), get_paramf() and
 * get_shader_param() (src/gallium/include/pipe/p_screen.h:115-127 of 21.3.9).
 * The driver keeps the 26.2.2 records in its own screen; these helpers seed
 * them as 26.2.2 does and answer 21.3.9's queries from them. */
#ifndef CHROME9_COMPAT_H
#define CHROME9_COMPAT_H

#include "pipe/p_defines.h"
#include "chrome9_pipe_caps.h"

struct pipe_context;
struct pipe_resource;
struct pipe_box;
struct pipe_screen;

void chrome9_u_init_pipe_screen_caps(struct pipe_screen *pscreen,
                                     struct pipe_caps *caps,
                                     const struct pipe_shader_caps *fs_caps,
                                     const struct pipe_shader_caps *gs_caps,
                                     int fd, int accel);
void chrome9_tgsi_exec_init_shader_caps(struct pipe_shader_caps *caps);
int chrome9_caps_param(const struct pipe_caps *caps, enum pipe_cap cap);
float chrome9_caps_paramf(const struct pipe_caps *caps, enum pipe_capf cap);
int chrome9_caps_shader_param(const struct pipe_shader_caps *caps,
                              enum pipe_shader_cap cap);
/* Mesa 21.3.9 pipe_context.create_surface and surface_destroy
 * (p_context.h of 21.3.9), which 26.2.2 removed: the 26.2.2 driver binds
 * surfaces by value (chrome9_framebuffer26.h). */
struct pipe_surface;
struct pipe_surface *chrome9_create_surface(struct pipe_context *pipe,
                                            struct pipe_resource *texture,
                                            const struct pipe_surface *tmpl);
void chrome9_surface_destroy(struct pipe_context *pipe,
                             struct pipe_surface *surface);
/* Mesa 26.2.2 u_default_clear_texture (util/u_surface.c:657). */
void chrome9_u_default_clear_texture(struct pipe_context *pipe,
                                     struct pipe_resource *tex,
                                     unsigned level,
                                     const struct pipe_box *box,
                                     const void *data);

#endif

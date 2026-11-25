/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_WGL_MESA_H
#define CIUKI_WGL_MESA_H
struct gl_context;
union gl_arg;
struct ciuki_w32_render3d_args;
int gl_mesa_bind(struct gl_context *);
void gl_mesa_unbind(struct gl_context *);
void gl_mesa_close(struct gl_context *);
int gl_mesa_dispatch(struct gl_context *,unsigned,const union gl_arg *,union gl_arg *);
int gl_mesa_present(struct gl_context *,int);
int gl_mesa_swap_control(struct gl_context *);
int gl_mesa_swap_interval(struct gl_context *,int);

void *gl_mesa_context(struct gl_context *);
void *gl_mesa_share_peer(struct gl_context *);
int gl_mesa_share(struct gl_context *,struct gl_context *);
int gl_mesa_extension(const char *);
void *gl_mesa_extension_proc(const char *);
int gl_mesa_lease(struct gl_context *,struct ciuki_w32_render3d_args *);
/* fx-d3dsav round 4: a window drawable's Mesa context whose family presents
 * windows on the GPU (cm_driver.window_present). */
int gl_mesa_window_present(struct gl_context *);
/* fx-glwindow (present.c): the first windowed Mesa swap reached the GPU region. */
void gl_mesa_window_swapping(struct gl_context *);
/* fx-d3dsav round 5 (present.c): the window drawable's DRM_OPEN was refused
 * (ERROR, negative errno): the region goes back, the refusal is the reason. */
void gl_mesa_window_refused(struct gl_context *, int error);
extern const char *gl_mesa_lease_refusal; /* fx-hlplay-gl: target, window, refused, size; fx-d3dsav round 5: window-open */
extern int gl_mesa_lease_error;
void gl_mesa_shutdown(void);
void gl_mesa_gamma_block(struct gl_context *);
/* fx-d3dsav round 2 (present.c): device gamma of a Mesa context on its lease. */
void gl_mesa_gamma_lease(struct gl_context *, uint32_t token, uint32_t generation, int family);
#endif

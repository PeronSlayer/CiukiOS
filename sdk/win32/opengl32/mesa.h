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
void *gl_mesa_context(struct gl_context *);
void *gl_mesa_share_peer(struct gl_context *);
int gl_mesa_share(struct gl_context *,struct gl_context *);
int gl_mesa_extension(const char *);
void *gl_mesa_extension_proc(const char *);
int gl_mesa_lease(struct gl_context *,struct ciuki_w32_render3d_args *);
/* fx-glwindow (present.c): the first windowed Mesa swap reached the GPU region. */
void gl_mesa_window_swapping(struct gl_context *);
extern const char *gl_mesa_lease_refusal; /* fx-hlplay-gl: target, window, refused, size */
extern int gl_mesa_lease_error;
void gl_mesa_shutdown(void);
void gl_mesa_gamma_block(struct gl_context *);
#endif

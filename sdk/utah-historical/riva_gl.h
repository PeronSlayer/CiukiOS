/* SPDX-License-Identifier: MIT
 * CiukiOS (fx-gpuhist round 17): the GL half of the Utah-GLX NV03 module. It plays the XFree86 3.3
 * server the unmodified GLX layer (GlxExtensionInit, the nv driver's GLXProcs) expects, as a
 * module-private emulation for WGL (owner decision of round 17: CiukiOS has no X11 GLX clients, so
 * there is no embedding X server and no xddx bridge), and gives riva_module.c a plain C interface
 * with no X, Mesa or kernel type in it. One session per process. */
#ifndef CIUKI_RIVA_GL_H
#define CIUKI_RIVA_GL_H
#include "riva_glue.h"

/* The drawable of a context: always the full-screen lease the session was opened for. */
struct ciuki_utah_target {
    unsigned width, height;
    int double_buffer;
    unsigned alpha_bits, stencil_bits;
};

/* Registers the glue attachment (the config's transport is the client library's), runs the
 * original GlxExtensionInit chipset selection and checks the nv driver enabled itself. 0, -EBUSY
 * (a session is live), -EINVAL, -ENODEV (the driver declined: software fallback of the server). */
int ciuki_utah_session_begin(const struct ciuki_riva_config *);
/* Destroys every context still alive and ends the session. */
void ciuki_utah_session_end(void);
unsigned ciuki_utah_contexts(void);

/* A context (visual, Mesa/nv context, window buffer), left current. NULL: refused (an alpha
 * buffer: the driver has none; more than 8 stencil bits; out of memory). `share` is another
 * context of this session or NULL. */
void *ciuki_utah_context_create(const struct ciuki_utah_target *, void *share);
void ciuki_utah_context_destroy(void *);
/* NULL detaches. 1 made current, 0 refused. */
int ciuki_utah_make_current(void *);
/* glXSwapBuffers of GLSwapBuffers: the vertex buffer is flushed, then the original blit and the
 * stream flush. 0 or the transport's -errno. */
int ciuki_utah_swap(void *);
/* glFinish: the stream is flushed and the engine drained. 0 or -errno. */
int ciuki_utah_finish(void);
/* A GL error raised on the current context (cm_error). */
void ciuki_utah_error(unsigned);

/* The Mesa 3.2 entry point named like the public WGL name ("glBegin"), NULL if the core has none
 * (generated table, build.py proc_table_source). */
void *ciuki_utah_proc(const char *);
#endif

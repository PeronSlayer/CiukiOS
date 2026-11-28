/* SPDX-License-Identifier: MIT
 * CiukiOS (fx-gpuhist round 17): the GL half of the Utah-GLX NV03 module. It plays the XFree86 3.3
 * server the unmodified GLX layer (GlxExtensionInit, the nv driver's GLXProcs) expects, as a
 * module-private emulation for WGL (owner decision of round 17: CiukiOS has no X11 GLX clients, so
 * there is no embedding X server and no xddx bridge), and gives riva_module.c a plain C interface
 * with no X, Mesa or kernel type in it. One session per process. */
#ifndef CIUKI_RIVA_GL_H
#define CIUKI_RIVA_GL_H
#include "riva_glue.h"

/* The drawable of a context: the full-screen lease the session was opened for, or (round 20, `window`) a window
 * drawable of a windowed session. A window context has its own server window record: the drawable's actual box
 * (x = y = 0, width, height: the picture sits at the origin of the back plane, the kernel owns the screen position
 * and the desktop's visible boxes) with one clip rectangle that is that box; it needs the session's `windowed`
 * attachment, a size within the screen's, and a back buffer (the front plane is the screen: never the client's). */
struct ciuki_utah_target {
    unsigned width, height;
    int double_buffer;
    unsigned alpha_bits, stencil_bits;
    int window;
};

/* Registers the glue attachment (the config's transport is the client library's), runs the
 * original GlxExtensionInit chipset selection and checks the nv driver enabled itself. 0, -EBUSY
 * (a session is live), -EINVAL, -ENODEV (the driver declined: software fallback of the server). */
int ciuki_utah_session_begin(const struct ciuki_riva_config *);
/* Destroys every context still alive and ends the session. */
void ciuki_utah_session_end(void);
/* fx-gpuhist round 18: the kernel moved the session to a new lease of the same layout (the client library
 * already replayed the texture heap). The driver caches the hardware's 3D state (the render surfaces, the
 * triangle object's state, the pixel sync): drop the capture of the lost session and force the original
 * full reload (rivaContext.bufRender, rivaReload3D, rivaSyncPix, every context's NewState) so that the
 * next draw of every context re-emits all of it. Contexts, textures and Mesa state are untouched.
 * 0, or -EINVAL without a live session. */
int ciuki_utah_session_rebind(void);
unsigned ciuki_utah_contexts(void);

/* A context (visual, Mesa/nv context, window buffer), left current. NULL: refused (an alpha
 * buffer: the driver has none; more than 8 stencil bits; out of memory). `share` is another
 * context of this session or NULL. */
void *ciuki_utah_context_create(const struct ciuki_utah_target *, void *share);
void ciuki_utah_context_destroy(void *);
/* NULL detaches. 1 made current, 0 refused. */
int ciuki_utah_make_current(void *);
/* glXSwapBuffers of GLSwapBuffers: the vertex buffer is flushed, then the original blit and the
 * stream flush. 0 or the transport's -errno. A window context has no blit (the kernel's PRESENT_WINDOW
 * is its swap): the vertex buffer is flushed, the stream sent and the engine drained, so the back plane the kernel
 * is about to copy is complete. */
int ciuki_utah_swap(void *);
/* glFinish: the stream is flushed and the engine drained. 0 or -errno. */
int ciuki_utah_finish(void);
/* A GL error raised on the current context (cm_error). */
void ciuki_utah_error(unsigned);

/* The Mesa 3.2 entry point named like the public WGL name ("glBegin"), NULL if the core has none
 * (generated table, build.py proc_table_source). */
void *ciuki_utah_proc(const char *);
#endif

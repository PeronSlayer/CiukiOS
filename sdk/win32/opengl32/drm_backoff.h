/* SPDX-License-Identifier: MIT
 * fx-r300 c23 (lead decision 3 of 2026-11-29; docs/design/f7-family-radeon-r300.md
 * 21.39): the back-off of opengl32's DRM gate while the display's device
 * keeps a client waiting.
 *
 * A kept client's device answers EAGAIN while it is away (the radeon module
 * frozen across a DOS full screen, c22) and libdrm 2.4.110 xf86drm.c
 * drmIoctl (624-632) repeats such an ioctl at once; on Linux the client's
 * process is frozen or sleeps meanwhile, here the repetition would be a
 * busy loop through the system call. libdrm stays upstream (sdk/gallium/
 * libdrm.c keeps its bounded restart): the pause is CiukiOS's, in the gate
 * the libdrm personality and the classic adapters call (mesa.c exchange).
 *
 * The first EAGAIN of a device request is returned at once (a transient
 * answer costs nothing, as before); each further one in a row pauses 1, 2,
 * 4, ... up to GL_DRM_BACKOFF_MAX_MS ms before it is returned. Any other
 * answer ends the streak. OPEN keeps its own bounded retry (mesa.c
 * open_transient); QUERY and CLOSE never wait here. With libdrm's 65536
 * restarts a request waits at most about 35 minutes before its EAGAIN
 * reaches Mesa. */
#ifndef CIUKI_GL_DRM_BACKOFF_H
#define CIUKI_GL_DRM_BACKOFF_H
#include <ciuki/abi.h>

#define GL_DRM_BACKOFF_MAX_MS 32u
struct gl_drm_backoff { unsigned streak; unsigned pauses; unsigned long long paused_ms; };

static inline int gl_drm_backoff_waits(const struct ciuki_w32_render3d_args *a)
{
    return a->action == CIUKI_R3D_DRM &&
           (a->kind == CIUKI_DRM_CONTROL || a->kind == CIUKI_DRM_CONTROL_REF || a->kind == CIUKI_DRM_WAIT_VBLANK ||
            a->kind == CIUKI_DRM_AGES || a->kind == CIUKI_DRM_UPLOAD || a->kind == CIUKI_DRM_READ);
}
/* The pause before the answer `e` of request `a` is returned (0: none). */
static inline unsigned gl_drm_backoff_ms(struct gl_drm_backoff *b, const struct ciuki_w32_render3d_args *a, int e)
{
    if (e != -11 || !gl_drm_backoff_waits(a)) {
        b->streak = 0;
        return 0;
    }
    unsigned n = b->streak < 64u ? b->streak++ : b->streak;
    if (!n) return 0;
    unsigned shift = n - 1u < 5u ? n - 1u : 5u;
    unsigned ms = 1u << shift;
    if (ms > GL_DRM_BACKOFF_MAX_MS) ms = GL_DRM_BACKOFF_MAX_MS;
    b->pauses++;
    b->paused_ms += ms;
    return ms;
}
#endif

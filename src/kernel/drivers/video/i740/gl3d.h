/* SPDX-License-Identifier: MIT
 * Family-private entry points of the Intel740 provider (owner.c) for its one
 * trusted 3D client, the Mesa 6.5.3 i740 renderer reached through the CiukiOS
 * DRM transport (i740_3d_drm.c, private DRM driver id 19). No process/SDK ABI:
 * the frontend calls these after the transport authenticated the process by the
 * display lease; it owns the scoped copy of the request. The pattern is the
 * Riva 128 provider's (riva128/gl3d.h, fx-gpuhist round 16). */
#ifndef CIUKI_I740_GL3D_H
#define CIUKI_I740_GL3D_H
#include "i740_3d_owner.h"
#include <stdbool.h>

struct i740_3d_client {
    void *ctx;
    /* Scoped copy of client bytes into kernel storage (0 or -EFAULT); used
     * only inside i740_3d_submit. */
    int (*copy_from)(void *ctx, void *kernel, const void *client, unsigned bytes);
};
/* What the client is told at OPEN (the ciuki_drm_info of i740_3d_drm.c). */
struct i740_3d_lease {
    struct i740_3d_layout layout;
    unsigned generation;
};
struct vfs;
/* The durable 3D attempt marker (key "i740-3d", display_attempt_marker), file
 * I/O OUTSIDE the display reservation: begin before open, end after the session
 * was handed back. A marker left by an earlier attempt blocks the 3D session
 * for this boot (the 2D owner is unaffected); open refuses (-EPERM) without it. */
int i740_3d_attempt_begin(struct vfs *);
int i740_3d_attempt_end(struct vfs *);
/* Inside a presenter section. -EOPNOTSUPP: not an active, unquarantined RGB565
 * 2D owner of an AGP i740 (8086:7800), a DOS mode lease, or no room for the
 * planes; -EBUSY: a session exists; -ENOMEM: no batch memory.
 * fx-i740win: window_width 0 opens the lease's session (the front plane is the
 * scanout); otherwise a window drawable's session of window_width x
 * window_height (i740_3d_plan_window: private planes; its frames reach the
 * screen only through i740_3d_present_window). */
struct fb_device;
int i740_3d_open(unsigned process, const struct i740_3d_client *, unsigned window_width, unsigned window_height,
                 struct i740_3d_lease *out);
int i740_3d_submit(unsigned process, unsigned generation, const void *words, unsigned dwords);
/* Revoke, idle proof, 2D hand-back, batch and texture memory returned. Failure
 * retains the session (retry). */
int i740_3d_close(unsigned process, unsigned generation);
int i740_3d_active(void);
/* The layout an open would use, without side effects beyond the once-per-boot
 * AGP bring-up; the same refusals. fx-i740win: _window plans a window
 * drawable's session of that size. */
int i740_3d_query(struct i740_3d_layout *out);
int i740_3d_query_window(unsigned width, unsigned height, struct i740_3d_layout *out);
bool i740_3d_available(uint32_t generation);
void i740_3d_bound_vfs(struct vfs **out);
/* The exclusive drawing claim of a render3d job, for requests that run in the
 * caller's thread. Leave pairs with a successful enter. */
int i740_3d_enter(uint32_t generation);
void i740_3d_leave(void);
/* Inside a section: bounded copy between a kernel buffer and a plane.
 * region CIUKI_DRM_FRONT/BACK/DEPTH: packed rows of width*2 bytes (the shared
 * client's span transfers, sdk/mesa/device.c); CIUKI_DRM_AGP_TEXTURE: bytes of
 * the AGP texture range. -ESTALE: no session; -EPERM: not its client. */
int i740_3d_transfer(unsigned process, unsigned generation, unsigned region, unsigned offset,
                     void *buffer, unsigned bytes, bool write);
/* Inside a section: the idle proof for the client's glFinish. */
int i740_3d_idle(unsigned process, unsigned generation);
/* Inside a section: the named plane shown on the scanout. FRONT is the scanout
 * itself (the client's swap copied into it); BACK is copied by a kernel-built
 * 2D copy through the verified path. -EOPNOTSUPP for a windowed session. */
int i740_3d_present_plane(unsigned process, unsigned generation, unsigned plane);
/* fx-i740win, inside a section: PRESENT_WINDOW of a windowed session, plane
 * CIUKI_DRM_FRONT or CIUKI_DRM_BACK into the window's visible boxes (screen
 * pixels, x1, y1, x2, y2; the window's client area at origin_x, origin_y) on
 * fb, which must be the scanout the session was planned on (-EOPNOTSUPP for
 * another generation, -EINVAL for another geometry). i740_3d_owner_present_window's
 * answers otherwise; count 0 is the idle proof. */
int i740_3d_present_window(unsigned process, unsigned generation, unsigned plane, const struct fb_device *fb,
                           const int32_t (*boxes)[4], unsigned count, int32_t origin_x, int32_t origin_y);
#endif

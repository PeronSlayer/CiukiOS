/* SPDX-License-Identifier: MIT
 * Family-private entry points of the RIVA128 provider for the one trusted 3D
 * client (the X server that runs the Utah-GLX module, sdk/utah-historical).
 * No process/SDK ABI: a frontend calls these with the display reservation
 * held, after it authenticated the process; it owns the user mapping of the
 * VRAM lease and the scoped user copy. */
#ifndef CIUKI_RIVA128_GL3D_H
#define CIUKI_RIVA128_GL3D_H
#include "nv3_3d_owner.h"

struct riva128_3d_client {
    void *ctx;
    /* Scoped copy of client bytes into kernel storage (0 or -EFAULT); used
     * only inside riva128_3d_submit. */
    int (*copy_from)(void *ctx, void *kernel, const void *client, unsigned bytes);
    /* Removes the client's CPU mapping of the VRAM lease. Returns 0 only once
     * no client write to VRAM can happen any more; failure keeps the 3D owner
     * and the lease. Called before the engine idle proof. */
    int (*revoke_view)(void *ctx);
};
/* The physical VRAM range the frontend may map for the client: BAR1 + 0 up
 * to the usable end (the PRAMIN words above it stay kernel-only), and the
 * numbers for the client glue's ciuki_riva_config. */
struct riva128_3d_lease {
    uint32_t physical, bytes;
    unsigned generation;
    struct nv3_3d_client_view view;
};
/* The durable attempt marker (riva128.cfg, as the 2D owner's attempt_begin/end), file
 * I/O OUTSIDE the display reservation: begin before open, end after the session
 * was handed back. A marker left by an earlier attempt blocks the session (and the 2D
 * accelerator) for this boot; open refuses (-EPERM) without begin.
 * -EBUSY/-EOPNOTSUPP: a session or marker exists, or the 2D owner is not active. */
struct vfs;
int riva128_3d_attempt_begin(struct vfs *);
int riva128_3d_attempt_end(struct vfs *);
/* -EOPNOTSUPP: not the boot RGB555 scanout of an active, unquarantined 2D owner
 * (or no room for the three surfaces and a texture heap); -EBUSY: a 3D session
 * exists, a DOS mode lease is active or the engine is not idle. */
int riva128_3d_open(unsigned process, const struct riva128_3d_client *, struct riva128_3d_lease *out);
int riva128_3d_submit(unsigned process, unsigned generation, const void *pairs, unsigned count);
/* Client-initiated or owner-initiated end: revoke the view, prove idle, hand the
 * 2D objects back, release the claim. Failure retains the session (retry). */
int riva128_3d_close(unsigned process, unsigned generation);
int riva128_3d_active(void);
/* Plans the layout the open would use, without a side effect (the QUERY); same refusals. */
int riva128_3d_query(struct nv3_3d_layout *out);
/* The 2D owner is active and unquarantined, a 16 bpp mode of this display generation. */
bool riva128_3d_available(uint32_t generation);
/* The marker volume the 2D start was given (file I/O outside the presenter only). */
void riva128_3d_bound_vfs(struct vfs **out);
/* Presenter section for requests that run in the caller's thread (the DRM client's
 * CONTROL and transfers): the exclusive drawing claim of a render3d job; -EBUSY while
 * the desktop draws or a mode change is under way. Leave pairs with a successful enter. */
int riva128_3d_enter(uint32_t generation);
void riva128_3d_leave(void);
/* Inside a section: bounded copy between a kernel buffer and a plane of the leased VRAM
 * (region CIUKI_DRM_TEXTURE/FRONT/BACK/DEPTH, offset relative to it). -ESTALE: no open
 * session; -EPERM: not its client/generation; -EINVAL: out of the plane. */
int riva128_3d_transfer(unsigned process, unsigned generation, unsigned region, unsigned offset,
                        void *buffer, unsigned bytes, bool write);
/* Inside a section: the engine idle proof for the client's glFinish. */
int riva128_3d_idle(unsigned process, unsigned generation);
/* Round 19 (decision 1): a windowed client (a window drawable's OPEN that asked for it). window_clip: the
 * desktop's visible boxes of its window, 4-tuples x1,y1,x2,y2 in screen pixels, which the verifier enforces on
 * everything that reaches the screen plane (count 0: nothing visible); not inside a section (it changes a
 * record only). present_window, inside a section: the back plane copied through the clip into the boxes
 * (composed by the kernel). handback2d, inside a section: the 2D objects returned to the desktop with the
 * session open (every windowed request ends with it). Errors as riva128_3d_submit's. A windowed session refuses
 * transfers of the FRONT region (the screen plane belongs to the desktop and to the boxes' pixels only). */
int riva128_3d_window_clip(unsigned process, unsigned generation, const int32_t (*boxes)[4], unsigned count);
/* origin: the window's screen position (the back plane's own origin is the window's: source = box - origin). */
int riva128_3d_present_window(unsigned process, unsigned generation, const int32_t (*boxes)[4], unsigned count,
                              int32_t origin_x, int32_t origin_y);
/* fx-gpuhist round 26 (lead decision 2): present_window's copy when the frame's layout is not the screen's
 * (drm.h drm_frame_conversion; mode a DRM_CONVERT_*): the engine proved idle, the back plane read by the CPU through
 * the kernel's view of the leased VRAM once, converted into the boxes of `fb` (the screen, linear mapping) with
 * drm_convert_copy; the screen is never read. Same boxes, origin and errors as present_window. */
struct fb_device;
int riva128_3d_present_convert(unsigned process, unsigned generation, const int32_t (*boxes)[4], unsigned count,
                               int32_t origin_x, int32_t origin_y, const struct fb_device *fb, unsigned mode);
int riva128_3d_handback2d(unsigned process, unsigned generation);
#endif

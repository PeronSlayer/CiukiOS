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
#endif

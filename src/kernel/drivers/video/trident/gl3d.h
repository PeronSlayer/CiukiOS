/* SPDX-License-Identifier: MIT
 * Family-private entry points of the TRIDENT provider for the one trusted 3D
 * client of a CyberBlade i1 (the Mesa 6.5.3 trident module of
 * sdk/mesa-historical behind the CiukiOS DRM transport). No process/SDK ABI:
 * the DRM frontend (i1_3d_drm.c) calls these after the transport authenticated
 * the process; the provider owns the kernel's view of the VRAM. */
#ifndef CIUKI_TRIDENT_GL3D_H
#define CIUKI_TRIDENT_GL3D_H
#include "i1_3d.h"

struct trident_3d_client {
    void *ctx;
    /* Scoped copy of client bytes into kernel storage (0 or -EFAULT); used only
     * inside trident_3d_submit. */
    int (*copy_from)(void *ctx, void *kernel, const void *client, unsigned bytes);
    /* Removes any CPU mapping of the VRAM lease the client has. 0 only once no
     * client write can happen any more; failure keeps the session and the lease. */
    int (*revoke_view)(void *ctx);
};
struct trident_3d_lease {
    uint32_t physical, bytes;     /* BAR0 and the usable VRAM (cursor page excluded) */
    unsigned generation;
    struct tri1_layout layout;
};
/* -EOPNOTSUPP: not a 16/32 bpp mode of an active, unquarantined 2D owner of a
 * 1023:8500, or no room for the planes and a texture heap; -EBUSY: a 3D or DRI
 * transaction exists or the engine is not idle. */
int trident_3d_open(unsigned process, const struct trident_3d_client *, struct trident_3d_lease *out);
int trident_3d_submit(unsigned process, unsigned generation, const void *pairs, unsigned count);
/* Client or owner end: revoke the view, prove idle, re-arm the 2D engine, release the claim.
 * Failure retains the session (retry). */
int trident_3d_close(unsigned process, unsigned generation);
int trident_3d_active(void);
/* The layout an open would use, without a side effect (the DRM QUERY); same refusals. */
int trident_3d_query(struct tri1_layout *out);
bool trident_3d_available(uint32_t generation);
/* Presenter section for requests that run in the caller's thread (DRM CONTROL and
 * transfers). -EBUSY while the desktop draws or a mode change is under way. */
int trident_3d_enter(uint32_t generation);
void trident_3d_leave(void);
int trident_3d_transfer(unsigned process, unsigned generation, unsigned region, unsigned offset,
                        void *buffer, unsigned bytes, bool write);
int trident_3d_idle(unsigned process, unsigned generation);
#endif

/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-gpuhist round 16): the client frontend of the Utah-GLX NV03 module.
 *
 * The kernel gives the client no mapping of the video memory (the same rule as the
 * Savage port's CIUKI_DRM_UPLOAD/READ): the upstream driver's direct stores through
 * vgaLinearBase (texture blocks, the CPU pixel routines of the back and depth buffers)
 * land in a RAM shadow of the leased range, and this unit keeps it coherent through
 * four copied requests: SUBMIT (verified stream), IDLE, UPLOAD, READ.
 *   - texture heap: every use of RIVA_TEX_BLOCK_ADDRESS (a counted build-copy edit) arms a
 *     diff; before the next stream the 4 KiB pages of the heap whose hash changed are
 *     uploaded (the heap is read once at creation, so the first diff is exact);
 *   - CPU pixels: ciuki_riva_pixel refreshes a plane from the card when a stream ran since
 *     its last access, then records the touched rows; they are uploaded before the next stream;
 *   - after every stream the planes the engine may have written are stale.
 * The boundary below is semantic (no abi.h); riva_wire.c maps it onto the DRM exchange. */
#ifndef CIUKI_RIVA_CLIENT_H
#define CIUKI_RIVA_CLIENT_H
#include "riva_glue.h"

struct ciuki_riva_device {
    void *ctx;
    int (*submit)(void *ctx, const void *pairs, unsigned bytes);              /* CMD_SUBMIT */
    int (*idle)(void *ctx);                                                   /* CMD_IDLE */
    int (*upload)(void *ctx, unsigned region, unsigned offset, const void *data, unsigned bytes);
    int (*read)(void *ctx, unsigned region, unsigned offset, void *data, unsigned bytes);
};
/* What the kernel's OPEN answered (struct ciuki_drm_info, the fields this client needs). */
struct ciuki_riva_layout {
    unsigned width, height, bpp;
    unsigned pitch;              /* colour and depth */
    unsigned front, back, depth, texture, texture_bytes;
    unsigned usable_bytes;       /* heap_first + heap_bytes: the addressable VRAM */
};
/* Allocates the shadow, reads the texture heap once and fills `out` for
 * ciuki_riva_register (linear_base is the shadow, transport the client's). 0 or -errno. */
int ciuki_riva_client_create(const struct ciuki_riva_device *, const struct ciuki_riva_layout *,
                             struct ciuki_riva_config *out);
/* Frees the shadow. The register()ed attachment must not be used afterwards. */
void ciuki_riva_client_destroy(void);
/* fx-gpuhist round 18 (lease rebinding): the kernel ended the session (a revoke) and started another on
 * a new lease of the SAME layout. The shadow and the attachment stay (the Utah session keeps its
 * pointers); only the transport changes. Everything the card held that the CPU side owns is replayed
 * to the new session: the whole texture heap (the shadow is the authority for it), then the plane rows
 * the CPU had written and not yet sent; the plane contents of the old session are gone, so every plane
 * reads back from the card at its next CPU access. -22 for another layout or no live client; the
 * transport's -errno if the replay fails (the caller then ends the new session: nothing half-bound).
 * *replayed gets the bytes uploaded. */
int ciuki_riva_client_rebind(const struct ciuki_riva_device *, const struct ciuki_riva_layout *,
                             unsigned long long *replayed);
/* Counters for the host test: streams, uploaded and read bytes, diff passes. */
struct ciuki_riva_client_stats { unsigned streams, uploads, reads, diffs, upload_bytes, read_bytes, errors, rebinds; };
void ciuki_riva_client_stats(struct ciuki_riva_client_stats *);
#endif

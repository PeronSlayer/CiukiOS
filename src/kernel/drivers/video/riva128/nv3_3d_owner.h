/* SPDX-License-Identifier: MIT
 * CiukiOS: the retained Riva 128 (NV03) 3D session under the display owner's
 * existing reservation. It owns no mapping, PCI authority or lock: the RIVA128
 * display provider calls it with the reservation held and supplies the I/O
 * (the same abstract BAR0 view the 2D engine uses), the scoped user copy and
 * the 2D hand-back. Layout and rules: docs/design/gpu-historical-ports.md,
 * "Round 15". No public ABI; the client is the one embedding X server that
 * runs the Utah-GLX module (sdk/utah-historical). */
#ifndef CIUKI_NV3_3D_OWNER_H
#define CIUKI_NV3_3D_OWNER_H
#include "nv3_3d_exec.h"

/* Smallest texture heap the client's RivaInitTextureHeap can use: its first
 * two 8 KiB blocks are reserved for the default and AA textures, plus two. */
#define NV3_3D_MIN_TEXTURE_BYTES 65536u
#define NV3_3D_ALIGN 256u
#define NV3_3D_RESERVED_TOP 0x8000u /* PRAMIN/cursor words, claimed by the display owner */

/* VRAM partition, computed from the display owner's facts only. */
struct nv3_3d_layout {
    unsigned width, height, bpp; /* bpp 15: RGB 5-5-5 in 16-bit words */
    unsigned pitch;              /* bytes, colour and depth surfaces alike */
    unsigned usable_bytes;       /* ram - NV3_3D_RESERVED_TOP: what the client may address */
    unsigned front, back, depth, texture, cache; /* VRAM byte offsets */
    unsigned texture_bytes;
};
/* The record the trusted frontend hands to the client glue (struct
 * ciuki_riva_config of sdk/utah-historical/riva_glue.h, minus the pointers). */
struct nv3_3d_client_view {
    unsigned ram_kbytes;
    unsigned bpp;
    unsigned width, height;
    unsigned pitch_colour, pitch_depth;
    unsigned buffer_offset[5];
    unsigned linear_size;
};

/* Mode admission and layout. front_offset is the scanout's offset inside VRAM
 * (the NV3 3D surfaces address VRAM from 0, so anything else is refused).
 * Returns 0, -EOPNOTSUPP (not 15 bpp / outside 256x128..1600x1200 / pitch
 * does not fit the engine), -ENOSPC (no 64 KiB texture heap after the three
 * surfaces), -EINVAL. Nothing is written on failure. */
int nv3_3d_plan(unsigned width, unsigned height, unsigned bpp, unsigned pitch_bytes,
                unsigned front_offset, unsigned ram_bytes, struct nv3_3d_layout *out);
void nv3_3d_client_view(const struct nv3_3d_layout *, struct nv3_3d_client_view *out);

struct nv3_3d_owner_ops {
    void *ctx;
    struct nv3_3d_io io; /* read16/write32/now_us/idle over the owner's BAR0 view */
    /* The caller's scoped copy of client bytes into kernel storage; 0 or
     * -EFAULT. Never given a kernel address that the client chose. */
    int (*copy_from)(void *ctx, void *kernel, const void *client, unsigned bytes);
    /* The upstream 2D re-arm (riva_port_reset_graphics); 0 or a negative errno. */
    int (*reset_graphics)(void *ctx);
    /* A failure after the first hardware write: the engine state is unknown. */
    void (*quarantine)(void *ctx, const char *why);
};

enum nv3_3d_state_kind { NV3_3D_CLOSED, NV3_3D_OPEN, NV3_3D_REVOKED, NV3_3D_HANDED_BACK };

/* Immovable and zeroed before open (it carries the 32 KiB staging copy: never
 * a kernel stack variable). */
struct nv3_3d_owner {
    enum nv3_3d_state_kind state;
    unsigned generation;  /* never 0 while open; every open takes the next */
    unsigned last_generation;
    unsigned client;      /* kernel process token of the one admitted client */
    struct nv3_3d_layout layout;
    struct nv3_3d_binding binding;
    struct nv3_3d_state vstate;
    struct nv3_3d_owner_ops ops;
    uint64_t budget_us;
    int busy;             /* no re-entry through a fallible callback */
    int engine_touched;   /* a hardware write happened in this session */
    int quarantined;      /* the engine state is unknown until a revoke proves idle */
    unsigned long streams, pairs_accepted, refusals, executions_failed;
    struct nv3_3d_pair stage[NV3_3D_MAX_PAIRS];
};

/* Opens the session: copies the layout and ops, builds the kernel-owned
 * binding (never client-derived), resets the verifier state. -EBUSY if a
 * session is open or revoked but not handed back; -EINVAL for a bad record. */
int nv3_3d_owner_open(struct nv3_3d_owner *, const struct nv3_3d_layout *,
                      const struct nv3_3d_owner_ops *, unsigned client, unsigned *generation);
/* One copied, verified, ordered and idle-proved stream. The client token and
 * generation must be the open's (-EPERM / -ESTALE). 0 on success; -EINVAL: the
 * verifier refused the whole stream (state untouched); -EFAULT: the copy
 * failed; -EBUSY: re-entry or the engine stalled mid-stream (quarantined);
 * -EIO: the idle proof failed (quarantined). */
int nv3_3d_owner_submit(struct nv3_3d_owner *, unsigned client, unsigned generation,
                        const void *client_pairs, unsigned pairs);
/* Round 19: the kernel's own streams. submit_kernel: a stream the kernel composed, through the same verifier,
 * executor and idle proof (no client copy). present_window: the client's back plane copied through the clip
 * into the boxes of its window (see nv3_3d_owner.c); boxes are 4-tuples x1,y1,x2,y2 in screen pixels, count 0
 * copies nothing. handback2d: the 2D objects given back to the desktop with the session still open, and the
 * verifier's picture of the hardware reset (the next stream sets its objects and clip again). The error
 * codes are submit's (-ESTALE, -EPERM, -EIO quarantined, -EBUSY, -EINVAL refused whole). */
int nv3_3d_owner_submit_kernel(struct nv3_3d_owner *, unsigned client, unsigned generation,
                               const struct nv3_3d_pair *pairs, unsigned count);
int nv3_3d_owner_present_window(struct nv3_3d_owner *, unsigned client, unsigned generation,
                                const int32_t (*boxes)[4], unsigned count, int32_t origin_x, int32_t origin_y);
int nv3_3d_owner_handback2d(struct nv3_3d_owner *, unsigned client, unsigned generation);
/* Stops admission, proves the engine idle, ends the generation. Idempotent;
 * an idle failure keeps the session quarantined and can be retried. */
int nv3_3d_owner_revoke(struct nv3_3d_owner *);
/* After revoke: programs the 2D objects back (ROP copy, full clip, 2D surfaces
 * front/front through the same verifier and executor), proves idle, then runs
 * ops.reset_graphics. Failure keeps the session in REVOKED. */
int nv3_3d_owner_restore2d(struct nv3_3d_owner *);
/* Round 19 (decision 1): the desktop's visible boxes of the client's window (historical/dri_clip.h), kept in the
 * binding the next streams are verified against; called under the display reservation before each windowed
 * request with the drawable lock held until it returned (core/display_drawable.c). -EINVAL: a box outside the
 * screen (the previous ones stay); -EBUSY: re-entry; -ESTALE: no open session. count 0: nothing is visible and
 * no screen write is admitted. set_fullscreen returns to the leased full screen. */
int nv3_3d_owner_set_window(struct nv3_3d_owner *, const int32_t (*boxes)[4], unsigned count);
void nv3_3d_owner_set_fullscreen(struct nv3_3d_owner *);
/* Frees the record for another open. Only a handed-back session closes. */
int nv3_3d_owner_close(struct nv3_3d_owner *);
#endif

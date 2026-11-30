/* SPDX-License-Identifier: MIT
 * CiukiOS (fx-sis315 rounds 2-3): the retained SiS 315/330 3D session under the display owner's
 * reservation. It owns no mapping, PCI authority or lock: the SiS display provider calls it with
 * the reservation held and supplies the queue writer (the upstream VRAM-queue path of the running
 * xf86-video-sis DDX, sis_port_queue3d), the idle proof (the DDX's sync), the scoped user copy and
 * the 2D hand-back. Grammar: docs/design/sis315-3d-commands.md; method and status:
 * docs/design/gpu-historical-ports.md, "Round 18". No public ABI. */
#ifndef CIUKI_SIS315_3D_OWNER_H
#define CIUKI_SIS315_3D_OWNER_H
#include "sis315_3d_exec.h"

#define SIS315_3D_ALIGN 64u
#define SIS315_3D_MIN_TEXTURE_BYTES (256u * 1024u)

/* Video-memory partition, computed from the display owner's facts only. */
struct sis315_3d_layout {
    unsigned chip_class;
    unsigned width, height, bpp;          /* bpp 16 (R5G6B5) or 32 (A8R8G8B8) */
    unsigned pitch;                       /* colour pitch, bytes (the scanout's) */
    unsigned depth_bpp;                   /* 16 (Z16) or 32 (Z32 / Z24S8) */
    unsigned depth_pitch;                 /* bytes */
    unsigned front, back, depth, texture; /* video-memory offsets */
    unsigned texture_bytes;
    unsigned vram_bytes;
    unsigned free_first, free_end;        /* the region the 2D DDX does not use */
};
/* Mode admission and layout. The back buffer, the depth buffer and the texture heap are carved
 * from [free_first, free_end), the region the DDX leaves free (below its command queue and
 * cursor). The back buffer starts a whole number of rows (pitch) after the front buffer. depth_bpp is the client's request: 16, or 32 for the ICD's 24/8 and 32-bit formats
 * (spec 6.2). Returns 0, -EOPNOTSUPP (class, depth or size the renderer does not support),
 * -ENOSPC (no 256 KiB texture heap after the surfaces), -EINVAL. Nothing is written on failure. */
int sis315_3d_plan(unsigned chip_class, unsigned width, unsigned height, unsigned bpp, unsigned depth_bpp,
                   unsigned pitch, unsigned front_offset, unsigned free_first, unsigned free_end,
                   unsigned vram_bytes, struct sis315_3d_layout *out);
void sis315_3d_binding_of(const struct sis315_3d_layout *, struct sis315_3d_binding *out);

struct sis315_3d_owner_ops {
    void *ctx;
    struct sis315_3d_io io;
    int (*copy_from)(void *ctx, void *kernel, const void *client, unsigned bytes); /* 0 / -EFAULT */
    int (*reset_2d)(void *ctx);        /* the DDX's resynchronisation after a 3D session */
    /* The first-use functional test's read-back: the bytes (2 or 4) at a video-memory offset
     * inside the session's back buffer, through the kernel's own view. 0 / -EIO. */
    int (*read)(void *ctx, unsigned offset, unsigned bytes, uint32_t *value);
    void (*quarantine)(void *ctx, const char *why);
};

enum sis315_3d_state_kind { SIS315_3D_CLOSED, SIS315_3D_OPEN, SIS315_3D_REVOKED, SIS315_3D_HANDED_BACK };

/* Immovable and zeroed before open (it carries the 136 KiB staging copy: never a stack variable). */
struct sis315_3d_owner {
    enum sis315_3d_state_kind state;
    unsigned generation, last_generation;
    unsigned client;
    struct sis315_3d_layout layout;
    struct sis315_3d_binding binding;
    struct sis315_3d_owner_ops ops;
    int busy, engine_touched, quarantined, selftest_failed;
    unsigned long streams, words_accepted, refusals, executions_failed;
    uint32_t stage[SIS315_3D_MAX_WORDS];
};

/* Same contract as the other historical 3D owners (riva128/nv3_3d_owner.h): open recomputes the
 * layout from the planner (-EINVAL when it differs), -EBUSY while a session exists. */
int sis315_3d_owner_open(struct sis315_3d_owner *, const struct sis315_3d_layout *,
                         const struct sis315_3d_owner_ops *, unsigned client, unsigned *generation);
/* One copied, verified, executed and idle-proved stream: 0; -EPERM/-ESTALE (client/generation);
 * -EINVAL (refused whole, nothing executed); -EFAULT; -EBUSY (re-entry); -EIO (queue or idle
 * failure after the first write: quarantined). */
int sis315_3d_owner_submit(struct sis315_3d_owner *, unsigned client, unsigned generation,
                           const void *client_words, unsigned words);
/* The first-use functional test (round 3, the same minimum the other admitted families run):
 * a kernel-built stream (initialisation, a 2D fill and one flat-coloured triangle in a 16x16
 * square at the top-left of the back buffer) through the verifier and executor, the idle proof,
 * then two pixels read back: one inside the triangle, one outside. 0; -EIO (queue or idle
 * failure: quarantined through ops.quarantine, the shared engine is in an unknown state);
 * -ENODEV (the engine is idle but drew wrong pixels: only the 3D path is unusable, the session
 * stays open for the caller's hand-back). Only in OPEN, before the client's first stream. */
int sis315_3d_owner_selftest(struct sis315_3d_owner *);
/* The test's stream for a layout (host comparison with the encoder): word count, or 0. */
unsigned sis315_3d_selftest_stream(const struct sis315_3d_layout *, uint32_t *out, unsigned capacity);
int sis315_3d_owner_revoke(struct sis315_3d_owner *);
/* After revoke: the class's initialisation stream (through the same verifier and executor),
 * the idle proof, then ops.reset_2d. Failure keeps the session REVOKED. */
int sis315_3d_owner_restore2d(struct sis315_3d_owner *);
int sis315_3d_owner_close(struct sis315_3d_owner *);
#endif

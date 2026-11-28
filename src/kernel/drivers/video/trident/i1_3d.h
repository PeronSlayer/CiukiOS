/* SPDX-License-Identifier: MIT
 * CiukiOS: the retained CyberBlade i1 (1023:8500) 3D session of the TRIDENT
 * display provider (fx-tridentxp). It owns no mapping, PCI authority or lock:
 * the provider calls it with its display reservation held and supplies the
 * register I/O (the same ordered MMIO view the 2D owner uses), the kernel's
 * view of the VRAM, the scoped client copy and the 2D re-arm.
 *
 * One client, one generation. A stream is copied once into kernel storage,
 * verified by the independent decoder (historical/trident_verify.c) against a
 * binding built here from the owner's numbers (never a client record), and
 * executed record by record with the engine drained between records. The
 * layout, grammar and sources: docs/design/gpu-historical-ports.md, "Round 17".
 * No public ABI. The Blade-engine grammar is admitted for every chip that
 * carries that engine (gpuhist_trident_blade_engine: Blade3D, CyberBlade
 * i7/i1/Ai1; fx-tridentxp round 2); the XP engine has its own grammar. */
#ifndef CIUKI_TRIDENT_I1_3D_H
#define CIUKI_TRIDENT_I1_3D_H
#include <stdbool.h>
#include "../historical/trident_verify.h"

#define TRI1_ALIGN 4096u            /* plane alignment inside the VRAM */
#define TRI1_RESERVED_TOP 4096u     /* the DDX cursor page, kernel-only */
#define TRI1_MIN_TEXTURE_BYTES 262144u
#define TRI1_MAX_TRANSFER 65536u

/* VRAM partition, computed from the display owner's facts only. */
struct tri1_layout {
    unsigned device;               /* PCI device ID, stamped by the provider (not by tri1_plan) */
    unsigned width, height, cpp;   /* cpp 2: RGB565, 4: ARGB8888 */
    unsigned pitch;                /* bytes of a colour row */
    unsigned vram_bytes;           /* all of it, the reserved cursor page included */
    unsigned front, back, depth, texture;   /* VRAM byte offsets */
    unsigned depth_cpp, depth_pitch;        /* 4: 24-bit in a 32-bit slot, else 2 */
    unsigned texture_bytes;
};
/* Mode admission and layout. Returns 0; -EOPNOTSUPP: not a 16/32 bpp mode of
 * 320x200..2048x1536 with a pitch of whole eight-pixel groups, or a surface
 * that would start beyond the engine's 8 MiB base range; -ENOSPC: no 256 KiB
 * texture heap after front, back and depth; -EINVAL. Nothing is written on
 * failure. The front surface may start anywhere the DDX put it. */
int tri1_plan(unsigned width, unsigned height, unsigned cpp, unsigned pitch_bytes,
              unsigned front_offset, unsigned vram_bytes, struct tri1_layout *out);

struct tri1_io {
    void *ctx;
    int (*read32)(void *ctx, unsigned offset, uint32_t *value);
    int (*write32)(void *ctx, unsigned offset, uint32_t value);
    uint64_t (*now_us)(void *ctx);
    int (*idle)(void *ctx);   /* 0 once every accepted command drained */
};
struct tri1_ops {
    void *ctx;
    struct tri1_io io;
    /* Scoped copy of client bytes into kernel storage: 0 or -EFAULT. */
    int (*copy_from)(void *ctx, void *kernel, const void *client, unsigned bytes);
    /* The kernel's own view of the VRAM (no client mapping exists): copy
     * `bytes` between `buffer` and VRAM byte `offset`; 0 or a negative errno. */
    int (*vram)(void *ctx, unsigned offset, void *buffer, unsigned bytes, bool write);
    /* The upstream 2D re-arm (trident_port_restore2d); 0 or a negative errno. */
    int (*restore2d)(void *ctx);
    /* A failure after the first hardware write: the engine state is unknown. */
    void (*quarantine)(void *ctx, const char *why);
};
enum tri1_state_kind { TRI1_CLOSED, TRI1_OPEN, TRI1_REVOKED, TRI1_HANDED_BACK };
enum tri1_region { TRI1_TEXTURE = 1, TRI1_FRONT = 2, TRI1_BACK = 3, TRI1_DEPTH = 4 }; /* CIUKI_DRM_* */

/* Immovable and zeroed before open (it carries the 48 KiB staging copy). */
struct tri1_owner {
    enum tri1_state_kind state;
    unsigned generation, last_generation;
    unsigned client;
    struct tri1_layout layout;
    struct gpuhist_trident_binding binding;
    struct tri1_ops ops;
    uint64_t budget_us;
    int busy, engine_touched, quarantined;
    unsigned long streams, pairs_accepted, refusals, executions_failed;
    struct gpuhist_trident_pair stage[GPUHIST_TRIDENT_MAX_PAIRS];
};
int tri1_open(struct tri1_owner *, const struct tri1_layout *, const struct tri1_ops *,
              unsigned client, unsigned *generation);
/* One copied, verified, ordered and idle-proved stream of `pairs`
 * (reg,value,width) triples. -ESTALE/-EPERM: not the open's generation/client;
 * -EINVAL: the verifier refused the WHOLE stream (nothing written); -EFAULT:
 * copy; -EBUSY: re-entry, or a stall mid-stream (quarantined); -EIO: idle
 * proof failed (quarantined). */
int tri1_submit(struct tri1_owner *, unsigned client, unsigned generation,
                const void *client_pairs, unsigned pairs);
/* The engine idle proof of the client's glFinish. */
int tri1_idle(struct tri1_owner *, unsigned client, unsigned generation);
/* Bounded copy between a kernel buffer and a plane: region TRI1_*, offset
 * relative to the plane. -EINVAL: outside the plane or over 64 KiB. */
int tri1_transfer(struct tri1_owner *, unsigned client, unsigned generation, unsigned region,
                  unsigned offset, void *buffer, unsigned bytes, bool write);
int tri1_revoke(struct tri1_owner *);     /* stop admission, prove idle, end the generation */
int tri1_restore2d(struct tri1_owner *);  /* after revoke: drain, re-arm the 2D engine */
int tri1_close(struct tri1_owner *);      /* only a handed-back session */
#endif

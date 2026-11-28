/* SPDX-License-Identifier: MIT
 * CiukiOS: the retained Intel740 3D session under the display owner's existing
 * reservation (the i740 DDX owner, owner.c). It owns no mapping, PCI authority or
 * lock: the owner calls it with the reservation held and supplies the MMIO view
 * the 2D path uses, the kernel batch buffers and fence, the scoped user copy,
 * the AGP texture range and the 2D hand-back. Grammar: docs/design/i740-3d-commands.md. No public ABI. */
#ifndef CIUKI_I740_3D_OWNER_H
#define CIUKI_I740_3D_OWNER_H
#include "i740_3d_exec.h"
#include <stdbool.h>

#define I740_3D_ALIGN 4096u
#define I740_3D_MIN_TEXTURE_BYTES 65536u
#define I740_3D_PROLOGUE_DWORDS (2u + I740_3D_REGS)

/* Local-memory partition, computed from the display owner's facts only. */
struct i740_3d_layout {
    unsigned width, height;    /* the scanout mode; 16 bits per pixel only */
    unsigned pitch;            /* bytes, colour and depth alike */
    unsigned local_bytes;
    unsigned reserved_end;     /* first byte past the DDX's own use (scanout, cursor, fbman) */
    unsigned front, back, depth;
    uint32_t texture_bus, texture_bytes; /* the AGP range granted for this session; 0, 0 without AGP */
};
/* front_offset is the scanout's offset in local memory, reserved_end the first
 * byte the 2D owner does not use (i740_port_offscreen_end); back and depth
 * follow it, page aligned. Returns 0, -EOPNOTSUPP (not 16 bpp / outside
 * 320x200..1600x1200 / pitch not a qword multiple or beyond the 9-bit qword
 * field), -ENOSPC (back and depth do not fit), -EINVAL (a texture range below
 * I740_3D_MIN_TEXTURE_BYTES, unaligned or past 4 GiB; no range at all is a
 * session whose texture records the verifier refuses). Nothing is written on
 * failure. */
int i740_3d_plan(unsigned width, unsigned height, unsigned bpp, unsigned pitch_bytes,
                 unsigned front_offset, unsigned reserved_end, unsigned local_bytes, uint32_t texture_bus,
                 uint32_t texture_bytes, struct i740_3d_layout *out);
/* fx-i740 round 4: the AGP choices of Intel's own Windows 98 driver (PV4.0,
 * docs/design/i740-3d-commands.md "AGP mode and texture budget").
 *
 * i740_agp_mode: the AGP command VGARTD.VXD programs (its enable routine,
 * vgartd.vxd obj3 0x301458..0x30169F): the highest rate both the bridge and the
 * device report among 1x and 2x (status bits 1:0 only; Force1XRate=1 in its
 * registry key keeps 1x), sideband addressing when both report it, the smaller
 * request depth of the two, no fast writes. Returned in drm_agp_mode form
 * (one rate bit), for agp_generic_enable. 0 when no common 1x/2x rate exists or
 * the bridge runs in AGP 3.0 mode (VGARTD does not enable AGP then).
 *
 * i740_agp_texture_budget: the AGP texture memory gfxdd32.dll lets the driver
 * commit (0xB00BA890: GlobalMemoryStatus dwTotalPhys rounded up to a MiB, less
 * 12 MiB, at most the aperture size GFX.vxd reads from the bridge's APSIZE,
 * IOCTL 0x13, at least 2 MiB; VGARTD's CommitOverhead default 0xC00 pages is the
 * same 12 MiB). CiukiOS also keeps it within what agpgart can allocate
 * (memory_allowed, agp_find_max; 0 = no limit known), within the aperture and
 * within I740_AGP_TEXTURE_MAX, rounded down to I740_AGP_COMMIT_BYTES (the unit in
 * which the owner commits pages on first use). 0 if that leaves less than
 * I740_3D_MIN_TEXTURE_BYTES. */
#define I740_AGP_COMMIT_BYTES (1u << 20)
#define I740_AGP_TEXTURE_MAX (256u << 20)   /* the largest 440LX/BX/VIA APSIZE; cm_device's limit */
#define I740_AGP_RAM_RESERVE (12u << 20)
#define I740_AGP_TEXTURE_FLOOR (2u << 20)
uint32_t i740_agp_mode(uint32_t bridge_status, uint32_t device_status, bool force_1x);
uint32_t i740_agp_texture_budget(uint32_t ram_pages, uint32_t aperture_bytes, uint32_t memory_allowed);
/* The documented default state, as the vendor context initialisation emits it:
 * flush, every register 00..26 at its default, flush. */
unsigned i740_3d_prologue(uint32_t *out, unsigned room);

struct i740_3d_owner_ops {
    void *ctx;
    struct i740_3d_io io;
    struct i740_3d_batch batch;        /* I740_3D_BATCH_BYTES of contiguous system pages and the fence */
    int (*copy_from)(void *ctx, void *kernel, const void *client, unsigned bytes);
    int (*reset_graphics)(void *ctx);  /* the DDX's 2D re-arm after a 3D session */
    void (*quarantine)(void *ctx, const char *why);
};

enum i740_3d_state_kind { I740_3D_CLOSED, I740_3D_OPEN, I740_3D_REVOKED, I740_3D_HANDED_BACK };

/* Immovable and zeroed before open (it carries the 32 KiB staging copy). */
struct i740_3d_owner {
    enum i740_3d_state_kind state;
    unsigned generation, last_generation;
    unsigned client;
    uint32_t fence_seq;                /* the last fence value stored; never 0 */
    struct i740_3d_layout layout;
    struct i740_3d_binding binding;
    struct i740_3d_state vstate;
    struct i740_3d_owner_ops ops;
    uint64_t budget_us;
    int busy, engine_touched, quarantined, prologue_done;
    unsigned long streams, dwords_accepted, refusals, executions_failed;
    uint32_t stage[I740_3D_MAX_DWORDS];
};

int i740_3d_owner_open(struct i740_3d_owner *, const struct i740_3d_layout *,
                       const struct i740_3d_owner_ops *, unsigned client, unsigned *generation);
/* One copied, verified stream of `dwords` words, executed from the kernel's
 * batch buffers (i740_3d_exec.h) up to its fence and the idle proof. The
 * first submission of a session is preceded by the default-state prologue.
 * -EPERM/-ESTALE: wrong client or generation; -EINVAL: the verifier refused the
 * whole stream; -EFAULT: copy failed; -EBUSY: re-entry or a FIFO stall
 * (quarantined); -EIO: the idle proof failed (quarantined). */
int i740_3d_owner_submit(struct i740_3d_owner *, unsigned client, unsigned generation,
                         const void *client_words, unsigned dwords);
/* Stops admission and proves the engine idle. Idempotent; retried after an idle failure. */
int i740_3d_owner_revoke(struct i740_3d_owner *);
/* After revoke: idle proof, then ops.reset_graphics. Failure keeps REVOKED. */
int i740_3d_owner_restore2d(struct i740_3d_owner *);
int i740_3d_owner_close(struct i740_3d_owner *);
#endif

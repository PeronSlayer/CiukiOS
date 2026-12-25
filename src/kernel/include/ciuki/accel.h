/* Synchronous optional framebuffer acceleration; framebuffer mutex owns calls.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_ACCEL_H
#define CIUKI_ACCEL_H
#include <ciuki/fbdev.h>
struct accel_cursor {
    uint32_t mask[32], image[32]; /* 32x32, left pixel in bit 31; image selects fg */
    uint32_t foreground, background; /* native framebuffer pixel values */
    /* fx-gamecursor2: the same colours as 0xRRGGBB when exact_rgb (fbdev
     * always sets them; drivers whose cursor colour registers take RGB, as
     * the Savage streams cursor's CR4A/CR4B stack does, use these instead
     * of re-expanding a packed pixel: on an 8-bpp palettised lease the
     * packed value is the program's palette index, not a colour). */
    uint32_t foreground_rgb, background_rgb;
    bool exact_rgb;
};
struct swdib_command;
struct accel_ops {
    void *ctx;
    int (*sync)(void *);
    int (*copy_rect)(void *, const struct fb_rect *, int32_t, int32_t);
    int (*fill_rect)(void *, const struct fb_rect *, uint32_t);
    int (*pattern_rect)(void *, const struct fb_rect *, const uint8_t[8], uint32_t, uint32_t);
    int (*cursor_set)(void *, const struct accel_cursor *);
    int (*cursor_move)(void *, int32_t, int32_t);
    int (*cursor_show)(void *, bool);
    int (*stop)(void *);
    unsigned (*capabilities)(void *); /* bit 0 rectangles, bit 1 cursor */
    bool (*cpu_ready)(void *); /* cached, nonwaiting console/panic check */
    /* f2-92, optional (NULL: not supported). Native-format rows, `stride`
     * bytes apart, for destination `dst`; only pixels inside `clip` are
     * written. Rows may be visible or engine-only (offscreen). */
    int (*write_rect)(void *, const struct fb_rect *dst, const struct fb_rect *clip,
                      const void *rows, uint32_t stride);
    /* Engine-only rows [*first, result); 0 when there are none. */
    uint32_t (*offscreen)(void *, uint32_t *first);
    /* The display service's completion waits run in 1 ms slices; between
     * slices `pause` releases the presenter lock (NULL: unsliced, bounded). */
    void (*set_pause)(void *, int (*pause)(void *), void *arg);
    /* Once, before the first write or offscreen use: prove both on the
     * hardware (saved block, LFB readback). Caller holds the presenter lock
     * and a full-screen drawing claim. 0: writes usable. */
    int (*verify_write)(void *);
    /* Part C: whole-record preparation/submission. Receives only immutable
     * kernel staging and retained targets, with one clip union. A refusal
     * must precede ALL fragments and cursor changes. Success proves idle,
     * except when queued_commands is set: sync then proves completion.
     * Only scanout/video targets are eligible; system surfaces use swdib.
     * command_bits uses (1u << CIUKI_CMD_*). ARGB is exact premultiplied
     * composition at current bpp, otherwise it must not be advertised. */
    uint32_t (*command_bits)(void *);
    int (*command)(void *, const struct swdib_command *);
    void (*cursor_limits)(void *, uint32_t *width, uint32_t *height);
    uint32_t (*command_features)(void *); /* optional BILINEAR / STRETCH bits */
    /* Optional exact edge-sampled SCALED (CIUKI_CAP_STRETCH). A clean refusal
     * precedes every fragment. Same retained targets/clip union as command. */
    int (*stretch_rect)(void *, const struct swdib_command *);
    /* fx-accellost, optional, presenter held: hide the hardware cursor of an
     * engine that no longer offers it (capability bit 1 cleared by a
     * quarantine). The cursor is not an engine writer. 0: hidden or none. */
    int (*cursor_off)(void *);
    bool queued_commands; /* command() only; legacy entry points stay synchronous */
    /* fx-s3virge, optional, presenter held: the driver's own monitor power
     * entry point (a ported DDX's DPMS function). mode is the VESA DPMS
     * state 0 on, 1 standby, 2 suspend, 3 off. -EOPNOTSUPP: use the firmware.
     * Positional initialisers of this structure stay valid. */
    int (*dpms)(void *, int mode);
    /* fx-deskaccel, optional, presenter held: wait for the start of the next
     * vertical blank the way the chip's DDX does (Savage: savage_regs.h
     * VerticalRetraceWait). 0 or a negative errno; the wait is the driver's
     * own bounded poll. */
    int (*wait_vblank)(void *);
    /* fx-deskaccel round 3, optional, presenter held: show the page starting
     * at `row` (0 or an aligned page inside the offscreen rows) as the DDX's
     * AdjustFrame does, after the engine's queued work completed; `wait`
     * then waits for the next vertical retrace to start (the new address is
     * latched there). -EINVAL for a row the driver cannot show. */
    int (*flip)(void *, uint32_t row, bool wait);
    /* fx-hlplay round 5, required with flip: the panic path's display start
     * reset to row 0 (core/console.c console_reclaim). Interrupts are off and
     * no lock is taken: register writes only, no engine wait, no allocation,
     * whatever request the panic interrupted. fx-legacydrm round 5: also
     * without flip, for a family whose DRI1 module page-flips a Mesa client
     * (fbdev_panic_scanout_home calls it whenever it is set). */
    void (*panic_home)(void *);
    /* fx-deskaccel round 6, optional, presenter held: the running CRTC's
     * vertical total, vertical sync start and displayed lines, read from the
     * chip's CRTC registers as its DDX programs them (Savage: VGA CR06/CR07/
     * CR10/CR12 plus CR5E, xf86-video-savage 2.3.9 SavageModeInit). 0 or a
     * negative errno. */
    int (*crtc_lines)(void *, uint32_t *total, uint32_t *sync_start, uint32_t *display);
    /* fx-deskmotion2, optional, presenter held: copy_rect without the final
     * wait (EXA: Copy/DoneCopy, then exaMarkSync instead of exaWaitSync).
     * The engine runs on; cpu_ready() is false and sync() is the WaitMarker
     * that proves it idle, with the driver's own bounded wait and fault
     * handling. Same validation and failure contract as copy_rect. */
    int (*copy_mark)(void *, const struct fb_rect *, int32_t, int32_t);
    /* fx-animfluid round 4, optional, presenter held: a kernel-only
     * write-combined alias of the engine-only rows: the address of row *first,
     * rows [*first, *end) `*pitch` bytes apart, valid until the next call into
     * the driver; NULL when the rows are not CPU-reachable write-combined (no
     * lease, 3D owner, MTRR WC refused). fbdev writes them only after the
     * engine's queued work completed (sync, cpu_ready), as EXA's exaWaitSync
     * before a CPU access, and drains the WC buffers afterwards. */
    uint8_t *(*offscreen_cpu)(void *, uint32_t *first, uint32_t *end, uint32_t *pitch);
    /* fx-legacydrm round 5 (docs/design/mesa-drm-port.md L.11, L.7.3 P2),
     * optional, presenter held by fbdev's power transaction (no 2D request,
     * no 3D section runs): a power cycle with the mode, the framebuffer and
     * its generation kept, instead of stop/start. resume false: the engine
     * idle, the family's Mesa client kept (its DRI1 module's own suspend: the
     * DDX's LeaveVT CP/CCE stop); resume true, after the firmware restored
     * the same mode: the 2D state the engine programs at activation again,
     * the cursor hidden for the desktop to set again, then the module's
     * resume. -EBUSY when the client cannot be kept (the classic stop path
     * then decides). */
    int (*power)(void *, bool resume);
    /* Private presenter handoff: release resident 2D rows before a 3D
     * owner allocates its heap. Called with no other drawing operation,
     * after idle proof; success returns scanout home and revokes aliases.
     * Failure retains ownership and prevents the 3D preparation. */
    int (*resident_release)(void *);
    /* Optional, presenter held after a failed batch: acknowledge a completed
     * in-place engine reset. The failed fence retains its error and partial
     * damage; nothing is replayed. 0 proves CPU safety and a usable engine
     * for subsequent work, with every affected 3D context invalidated.
     * Any other result follows the existing stop/quarantine path. */
    int (*recover_engine)(void *);
    /* Optional retained DOS session, presenter held. NULL next parks the
     * existing screen/clients and returns exclusive VGA authority; non-NULL
     * restores that same lifetime against a verified matching framebuffer's
     * new active lease. Reserve backing before hardware changes. Failure
     * retains backing and closes admission; EOPNOTSUPP must precede changes.
     * EINPROGRESS means LeaveVT began: withdraw the front and retain this
     * owner for retry/rollback, even though its park failed.
     * Ordinary mode changes/unbind still use stop. Kernel interface only.
     * fx-chromerec Part 9: a failed session(ctx,next) leaves the device as
     * session(ctx,NULL) left it (legacy VGA I/O and A0000h-BFFFFh released
     * with no CPU alias, EnterVT's registers restored to its entry state,
     * storage and authority retained), whatever the engine certificate;
     * the contract and its sources are in video/display_session.h. */
    int (*session)(void *, const struct fb_device *next);
    /* Return the positive authorized byte count, up to the requested extent,
     * of the retained session's measured exclusive CPU aperture, or errno.
     * The common DOS mapper withdraws its alias before session resumes. */
    int (*session_aperture)(void *, uint32_t start, uint32_t bytes);
    /* Private common containment transaction, presenter held. Keeps mode,
     * generation, clients and BOs; success requires the driver's complete
     * reinitialization and functional certificate. Failure retains them. */
    int (*recover_live)(void *);
};
struct vfs;
/* -EOPNOTSUPP guarantees no submission and no modified pixels. Legacy
 * success proves completion; queued command success needs sync. Any other
 * error may have partially executed. */
#endif

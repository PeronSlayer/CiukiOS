/* Boot framebuffer device and integer damage presenter (F1).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_FBDEV_H
#define CIUKI_FBDEV_H

#include <stdint.h>
#include <stdbool.h>
#include <ciuki/sync.h>
#include <ciuki/ckm_export.h>
#include <ciuki/registry.h>

/* Hardware waits retain presenter ownership and lift only its own hold. */
CKM_EXPORT void fbdev_hw_wait_point(void);

#ifndef EBUSY
#define EBUSY 16
#endif

#ifndef ENODEV
#define ENODEV 19
#endif

struct fb_rect { int32_t x, y, width, height; };
struct fb_surface {
    const void *pixels;             /* little-endian 0xXXRRGGBB; X ignored */
    uint32_t width, height, pitch;   /* pitch in bytes, may be unaligned */
    uint32_t size;                  /* accessible allocation extent in bytes */
};
struct fb_device {
    uint32_t width, height, pitch, size, phys;
    uint8_t *mapped;
    uint8_t bpp;
    uint8_t red_size, red_pos, green_size, green_pos, blue_size, blue_pos;
    uint8_t rsvd_size, rsvd_pos;
    uint16_t mode_id;              /* active VBE mode */
    bool present;
    int handle;
    gen_t generation;
    /* fx-vesaddx: the adapter has no linear frame buffer. mapped and phys
     * are a RAM shadow of the frame; fbdev's window task presents it through
     * the VESA driver's bank window. Always false for a linear mode. */
    bool windowed;
};

/* Call once after registry/vmm initialization, in thread context with IF=1.
 * Missing LFB succeeds with present=false. Invalid metadata/claim fails
 * before framebuffer access. Further calls leave the active mode untouched. */
int fbdev_init(void);
/* fx-vesaddx: after input initialization, thread context. When the loader
 * found no linear mode and exported windowed ones (linear=0), set the best
 * of them through the firmware-video service and publish the RAM shadow as
 * the frame buffer. 0 when not applicable (a linear frame buffer, no
 * windowed mode, safe text console); negative errno when the mode set
 * failed, the text console then stays. */
int fbdev_windowed_start(void) __attribute__((weak));
struct vfs;
/* Queue only after storage mount and driver activation; never touches the
 * engine synchronously. Safe mode retains software presentation. */
void fbdev_accel_schedule(struct vfs *);
/* fx-kmod K1: registers the display class with the module loader (idempotent). */
void fbdev_kmod_register(void);
/* Worker-only saved-pixel probe. Register setup runs without this exclusion;
 * the pending initialization pins the mode until publication completes. */
CKM_EXPORT int fbdev_accel_probe(const struct fb_device *, int (*probe)(void *), void *);
/* Presenter and either accel_probe's drawing claim or a mode-change stop.
 * Borrow a pinned KMS BO from the bound display owner. The firmware claim
 * remains the mode-generation pin; its original mapping is retained until
 * stop withdraws the BO, before the provider unmaps/frees it. NULL restores
 * that original view. No ownership or mapping is acquired by this call. */
CKM_EXPORT int fbdev_accel_scanout(uint32_t generation, const struct fb_device *view);
/* fx-q3cpu round 8: the display marker worker's step after the driver's
 * start, while its activation is still in progress (the ops published, no
 * drawing request or 3D pin admitted yet): presenter and drawing claim held
 * as for fbdev_accel_probe, so no CPU drawer's sync/cpu_ready reaches the
 * driver meanwhile. No VFS and no serial record inside. -EBUSY if a drawer
 * holds the claim or the mode is changing. */
CKM_EXPORT int fbdev_accel_exclusive(const struct fb_device *, int (*step)(void *), void *);
CKM_EXPORT const struct fb_device *fbdev_get(void);
/* f1-23 transaction: submissions stop and both presenter/console mappings
 * are revoked before firmware. commit remaps validated, claimed geometry;
 * failure leaves the device unavailable until a confirmed restore commits. */
CKM_EXPORT int fbdev_change_begin(void);
/* fx-revokebusy: a mode change is waiting for the DRM client transactions in
 * flight or admitting (fbdev_change_begin, from after its wait for a 3D job
 * in flight to its return): its accelerator stop closes the 3D owner's
 * client itself, so the DRM reap leaves the client alone meanwhile
 * (drivers/video/drm/drm.c drm_reap). An atomic read, no lock: callable in
 * any context. */
CKM_EXPORT bool fbdev_change_pending(void);
/* fx-modeset round 3 (N1): true only on the task running the accelerator
 * stop inside a mode change's own admission (fbdev_change_begin, not a
 * recovery): never for fbdev_power_stop, a recovery or a diagnostic stop.
 * The Savage owner gives a native lease's return to the provider's LeaveVT
 * only in that stop (s3savage/owner.c lease_handover). No lock. */
CKM_EXPORT bool fbdev_change_stopping(void);
/* True only on the task running a presenter-owned accelerator stop during
 * mode/recovery admission, power shutdown or batch recovery. No lock. */
CKM_EXPORT bool fbdev_stop_task(void);
/* fx-kmod K2: a display attempt (marker worker) is queued or running (drivers/fbdev.c). */
CKM_EXPORT bool fbdev_attempts_busy(void);
/* fx-legacydrm round 5 (docs/design/mesa-drm-port.md L.11, L.7.3 P1-P3):
 * the display's power transaction with the mode, the framebuffer claim and
 * its generation kept (no accelerator stop, no commit), for a bound
 * accelerator with accel_ops.power. begin: thread context, no lock held; a
 * parked 3D claim is released as for a mode change (fbdev_change_pending),
 * then (bounded wait for the 3D job in flight) no 2D request, present or 3D
 * section runs until end. -EOPNOTSUPP without the op (the caller takes the
 * stop path), -EBUSY while anything else owns the display. accel: the op
 * under the presenter; between a successful suspend and the resume call
 * the firmware may run (fbdev_firmware_ready). A failed resume quarantines
 * the accelerator (CPU path). end: the transaction over. */
int fbdev_power_begin(void);
int fbdev_power_accel(bool resume);
void fbdev_power_end(void);
/* Recovery may resume a previously quiesced/released framebuffer, never a
 * quarantined resource or a still-running writer. */
int fbdev_change_recover_begin(void);
/* Qualified reset admission, or reset inside an admitted recovery change.
 * Firmware broker must gate video entry and lend stopped VGA access,
 * without nesting its request mutex over this function's presenter.
 * On success the framebuffer is revoked and the change remains admitted. */
const char *fbdev_display_reset_access(void);
int fbdev_change_reset_begin(void);
CKM_EXPORT int fbdev_change_commit(const struct fb_device *next);
/* Reserve and clear a stopped scanout span before programming its next mode.
 * Temporary kernel alias only; no presentation authority is published.
 * expand=false preserves a provider preflight's generation: any extra span
 * is claimed only for the clear and released before that provider enters. */
int fbdev_change_reserve(uint32_t bytes, const struct fb_device *scanout, bool expand);
/* KMS console publication. Keeps the bound accelerator and its device
 * leases; stops CPU drawing across upstream hotplug/lastclose/modesets.
 * A same-task presenter section may borrow the exclusion. The supplied
 * mapping belongs to the provider and remains pinned until end. */
CKM_EXPORT int fbdev_kms_begin(void);
CKM_EXPORT int fbdev_kms_publish(const struct fb_device *);
CKM_EXPORT int fbdev_kms_withdraw(void);
CKM_EXPORT void fbdev_kms_end(bool drawable, bool firmware);
/* fx-intelops round 11 (lead decision 1 of R10.8): the change transaction
 * (begin, commit, end) is the common display-driver interface the in-kernel
 * families use; INTEL.CKM's i810/i815 DDX owner (intelddx/owner.c) runs it
 * for its native publication and hand-back. */
CKM_EXPORT void fbdev_change_end(void);
/* Private native-driver aperture transaction (family contract 21.17).
 * Inside an admitted, stopped linear mode change, replace its proven claim
 * atomically with a containing page-aligned aperture. Output is immutable;
 * failure preserves it and the admitted change. Success returns CLAIMED:
 * activate before device access. No native framebuffer is published here.
 * Thread context, IF=1, no display lock; call from the lifecycle worker,
 * never a probe. All three operations refuse an already-owned presenter. */
struct fbdev_aperture_lease {
    int handle;
    gen_t generation;
    uint32_t start;
    uint32_t end;
};
CKM_EXPORT int fbdev_change_take_aperture(uint32_t start, uint32_t bytes, const char *owner,
                                        struct fbdev_aperture_lease *out);
/* First drain/close every delegated view. Proof must stop DMA, revoke all
 * mappings and restore firmware registers; it runs without the presenter
 * and is not retained. Success permits firmware restore, never CPU drawing.
 * False proof quarantines and retains the closed transaction. */
/* The proof has registry_idle_proof_fn's type, spelled out: fbdev.h is also
 * included where <ciuki/registry.h> resolves to the SDK's user registry API. */
CKM_EXPORT int fbdev_aperture_quiesce(const struct fbdev_aperture_lease *lease,
                                    bool (*proof)(int handle, gen_t generation));
/* After quiesce AND a confirmed firmware restore, narrow ownership to the
 * contained frame, map/activate and publish. Only success consumes the lease
 * and permits change_end. Failed mapping/activation retains quarantine. */
CKM_EXPORT int fbdev_aperture_restore(const struct fbdev_aperture_lease *lease,
                                    const struct fb_device *confirmed);
/* fx-q3vbe: true only inside a change whose begin stopped (or abandoned) the
 * bound accelerator, or without a framebuffer. Every firmware video call
 * (biosvm) requires it, for every accelerated family. */
CKM_EXPORT bool fbdev_firmware_ready(void);
/* fx-hlplay round 4: the firmware may move the display start of the present
 * lease: a linear mode, no accelerator running or starting, no change. */
bool fbdev_flip_firmware_ready(void);
/* fx-q3vbe: black the committed mode (firmware preserved memory, VBE D15). */
void fbdev_change_clear(void);
/* fx-sessionr3: withdraw the frame committed inside this change (unproven). */
int fbdev_change_withdraw(void);
/* fx-accellost: stop a quarantined accelerator its driver calls recoverable
 * and run the production activation again. Outside every display lock;
 * -EBUSY: the display is owned (mode change, activation, 3D pin), retry. */
CKM_EXPORT int fbdev_accel_recover(const char *trigger);
/* Kernel display service: retained-client recovery only. EOPNOTSUPP means
 * this owner has no source-qualified no-mode-change transaction. */
int fbdev_accel_recover_live(const char *trigger);
/* fx-selftest2: the accelerator's session evidence for the self-test, under
 * the presenter. Counters are cumulative since boot (the caller keeps its
 * own baseline); the driver part comes from display_driver.evidence, whose
 * cursor read-back runs only when read_cursor and no mode change, engine
 * request or batch owns the display. cursor: 1 enabled, 0 disabled, or a
 * negative errno when it was not read. Strings are static labels or NULL. */
struct fbdev_selftest {
    bool initialized, accelerated, initializing, queued, blocked, quarantine_block, driver_evidence;
    unsigned capabilities;                  /* bit 0 rectangles, bit 1 cursor */
    uint32_t offscreen_rows;
    uint32_t blocks, quarantine_latches;    /* permanent blocks; quarantine latches */
    uint32_t stop_failures, stop_refused, stop_unsafe, stop_abandoned;
    /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 4): transient
     * refusals (stop_refused) that a later stop attempt settled (the change
     * went on: a clean stop, or a final failure counted on its own). The
     * refusals not settled yet are stop_refused - stop_retried, always the
     * most recent ones. stop_failures still counts every failed attempt. */
    uint32_t stop_retried;
    int last_stop_error;
    uint32_t recover_scheduled, recover_refused;
    int last_recover_error;
    char last_recover_trigger[32], last_recover_why[32];   /* copies (fx-kmod KM10.7 rule 1); empty: none */
    int cursor;
    uint32_t stop_resets, recoveries;
    int stop_reset_error;
};
int fbdev_selftest(struct fbdev_selftest *, bool read_cursor);
int fbdev_mode_decode(uint16_t id, const uint8_t info[256], struct fb_device *out);
void console_framebuffer_changed(const struct fb_device *dev);
void console_framebuffer_revoke(void);
CKM_EXPORT bool fbdev_rect_valid(const struct fb_rect *rect);
/* No scaling: source (0,0) maps to dst (x,y). dst dimensions must fit src.
 * Clip at all screen edges, advancing the source for left/top clipping.
 * Empty/outside rectangles succeed; invalid requests write nothing.
 * Source storage must remain readable and disjoint from the destination.
 * Live calls require thread context with IF=1 and serialize presenters
 * with a sleeping mutex, keeping IF=1.
 * Console owns pixel rows [0, rows), registered once during console setup
 * before live presentation by fbdev_console_region.
 * On this uniprocessor, console_begin/end bracket a short irq_save section
 * per text line; they never sleep or spin. Present/fill atomically claim
 * overlapping rows while IF=1 and return -EBUSY if the console is drawing.
 * Console skips pixels (retaining history) while a presenter owns its rows.
 * Private shadow renderers are independent. Panic stays lock-free: no mutex,
 * allocation or waiting is introduced; a preempted present may suppress pixels. */
void fbdev_console_region(unsigned rows);
bool fbdev_console_begin(void);
bool fbdev_cpu_ready(void);
unsigned fbdev_native_capabilities(void);
void fbdev_console_end(void);
/* Live damage operations: */
int fbdev_present(const struct fb_surface *src, const struct fb_rect *dst);
/* fx-gldemo2: a 3D client's claim holds the drawing domain (entered in a
 * job or parked between its requests); grants.c grant_present waits for its
 * running job, bounded, instead of refusing the desktop's present. */
bool fbdev_render3d_claimed(void);
/* fx-legacydrm round 6 (lead decision R5-6; docs/design/mesa-drm-port.md
 * L.12.1): a DRI1 module's page flip shows one of its client's private
 * planes. Inside the family's 3D section (presenter held), after the module
 * queued a flip: OFFSET is that plane's byte offset from the framebuffer's
 * start (0: row 0 again, after the module's cleanup or a release); settled:
 * the engine has executed the flip. Screen captures (CAPTURE, the SSH
 * snapshot) and the lease's software pointer then follow the page the CRTC
 * shows. pointer_owed: the software pointer waits for the queued flip (the
 * family waits for it, bounded, before it parks). */
CKM_EXPORT void fbdev_render3d_scanout(uint32_t offset, bool settled);
CKM_EXPORT bool fbdev_render3d_pointer_owed(void);
/* Internal bounded native row upload, <=256 pixels. Generation checked
 * under the presenter lock, acceleration drained, WC writes drained. */
int fbdev_present_native(uint32_t generation, unsigned x, unsigned y,
                          const void *pixels, unsigned count);
/* fx-swpresent: the same contract for a band of rows (stride bytes apart in
 * pixels), one presenter hold, at most FBDEV_NATIVE_BAND_BYTES native bytes. */
#define FBDEV_NATIVE_BAND_BYTES 32768u
int fbdev_present_native_rows(uint32_t generation, unsigned x, unsigned y, unsigned width,
                              unsigned rows, const void *pixels, uint32_t stride);
/* fx-hlplay round 2: the same band, from rows that are already in the
 * native format where they lie (a leased program's pinned pages): span
 * returns the bytes of band row ROW from byte AT on and how many of them are
 * contiguous (at least one pixel), or NULL. No intermediate copy. */
typedef const void *(*fbdev_span_fn)(void *ctx, unsigned row, uint32_t at, uint32_t *bytes);
int fbdev_present_native_spans(uint32_t generation, unsigned x, unsigned y, unsigned width,
                               unsigned rows, fbdev_span_fn span, void *ctx);
/* fx-hlplay round 4: page flip of a present lease (display_present.c).
 * The leased mode has two pages, rows [0, height) and [row, row+height);
 * the program's frame is written into the hidden one, which is then shown
 * from the next vertical retrace: the scanout never shows a frame being
 * written. The family implements the display start: the active accelerator's
 * accel_ops.flip/wait_vblank (Savage: xf86-video-savage 2.3.9
 * SavageDoAdjustFrame, written by its write_rect into its offscreen rows),
 * or, with no accelerator, the VESA driver's VESAAdjustFrame (VBE 4F07h
 * BL=80h, "Set Display Start during Vertical Retrace") with the second page
 * written by the CPU. fbdev_flip_page returns the second page's first row
 * (and the hidden page in *hidden, 0 or that row) or 0 when the mode's video
 * memory cannot hold it or no family can show it: the caller then copies
 * into the visible page as before. */
uint32_t fbdev_flip_page(uint32_t generation, const char **method, uint32_t *hidden);
/* A band of native rows (fbdev_present_native_rows' contract) into rows
 * [page+y, page+y+rows) of PAGE (0 or the second page's row). */
int fbdev_flip_rows(uint32_t generation, uint32_t page, unsigned x, unsigned y, unsigned width,
                    unsigned rows, const void *pixels, uint32_t stride);
/* Before writing the page the scanout showed until the last flip: returns
 * once that flip is on screen (a retrace began since; at most one frame). */
int fbdev_flip_settle(uint32_t generation);
/* Show PAGE (0 or the second page) from the next vertical retrace. */
int fbdev_flip_show(uint32_t generation, uint32_t page);
/* Row 0 shown again and the second page released (lease end); idempotent. */
void fbdev_flip_home(void);
/* fx-hlplay round 5: the refresh period fbdev_flip_settle waits out and its
 * source: "crtc" (the timing programmed with the mode: a VBE 3.0
 * CRTCInfoBlock built from the EDID detailed timing, display.c), "retrace"
 * (measured between two vertical retraces of the running CRTC: the engine's
 * wait_vblank, or two VBE 4F07h BL=80h calls), "edid-range" (the monitor's
 * slowest accepted vertical rate, EDID range limits descriptor) or "assumed"
 * (50 Hz). 0 without a live flip of GENERATION. */
uint32_t fbdev_flip_timing(uint32_t generation, const char **source);
/* fx-hlplay round 5, panic path (core/console.c console_reclaim): interrupts
 * off, no lock, no firmware, no engine wait. Every family that flips resets
 * its display start to row 0 (accel_ops.panic_home). */
void fbdev_panic_scanout_home(void);
/* fx-hlplay round 5, panic path, after the fatal screen is drawn into row 0
 * (core/fatal.c): the VBE method's display start is a BIOS call, never made
 * with interrupts off, so the screen is copied into the second page too and
 * shows whichever page the CRTC scans. */
void fbdev_panic_mirror(void);
/* Snapshot packed native bytes (row padding removed) into a buffer with
 * width*height*4 capacity. Caller retains the mode description for conversion.
 * fx-hlplay round 5: the rows are read from the page the display shows (a
 * flipped lease's second page, a CIUKI_ACCEL_FLIP page), not always row 0. */
int fbdev_capture(uint32_t generation, uint32_t *pixels, uint32_t capacity);
/* fx-ota ssh: a band of native rows (ciuki-screenshot captures in bands). */
int fbdev_capture_rows(uint32_t generation, unsigned first, unsigned rows, void *pixels, uint32_t capacity);
int fbdev_fill(const struct fb_rect *rect, uint32_t colour);
/* Exclusive ownership handoff in an unchanged mode: complete a black fill
 * through the common presenter, without changing its mapping/generation. */
int fbdev_present_black(void);
struct ciuki_accel_request;
int fbdev_accel_request(const struct ciuki_accel_request *);
/* Native lease surfaces, serialized with all framebuffer/engine writers.
 * info qualifies offscreen access and returns the cache epoch; command
 * refuses a changed epoch before submitting anything. READ/WRITE staging
 * contains exactly rect.width*bpp/8 bytes per row. No conversion/replay. */
int fbdev_resident_info(uint32_t generation, bool acquire, uint32_t *first, uint32_t *end, uint32_t *epoch);
bool fbdev_resident_can_flip(uint32_t generation, uint32_t epoch);
/* Read-only DONOTWAIT admission before any SHOW preparation (including
 * cursor exclusion). No sync or heap query; command rechecks on submission. */
int fbdev_resident_admit(uint32_t generation, uint32_t epoch);
int fbdev_resident_command(uint32_t generation, uint32_t epoch, unsigned operation,
                           const struct fb_rect *rect, int32_t x, int32_t y,
                           uint32_t colour, void *rows, uint32_t pitch);
/* fx-deskaccel round 3: show row 0 again after CIUKI_ACCEL_FLIP (grant close). */
void fbdev_scanout_home(void);
int fbdev_cursor_track(uint32_t generation, int32_t x, int32_t y); /* fx-t31-ui */
/* f2-92 CIUKI_ACCEL_WRITE band (see fbdev.c): 0 engine, 1 CPU, <0 error. */
int fbdev_accel_write_epoch(uint32_t, const struct fb_rect *, const struct fb_rect *, void *, uint32_t, uint32_t);
int fbdev_accel_write(uint32_t generation, const struct fb_rect *dst, const struct fb_rect *limit,
                      void *rows, uint32_t stride);
struct ciuki_accel_info;
int fbdev_accel_info(uint32_t generation, struct ciuki_accel_info *);
struct ciuki_display_engine_info;
int fbdev_engine_info(uint32_t generation, struct ciuki_display_engine_info *);
/* H-page native-only comparison; no software replay, bounded/cancellable.
 * Driver-specific sweeps run separately. Retained markers forbid activation. */
int fbdev_accel_validate(uint64_t deadline, bool (*cancel)(void *), void *, uint32_t *tested);
CKM_EXPORT int fbdev_accel_diagnostic(struct vfs *, uint64_t, bool (*)(void *), void *, uint32_t *);
/* fx-kmod K2 (KM11): a hardware-check boot loads the bound adapter's module
 * stub (keyed attempt, load, probe, commit; the attempt cleared after
 * probe) so the H page sees the provider's own hooks. 0: the adapter is a
 * loaded provider or was no stub; -EIO retained/unavailable attempt;
 * -EOPNOTSUPP refused; -EBUSY/-EPERM as fbdev_accel_diagnostic. */
int fbdev_accel_stub_load(struct vfs *);
void fbdev_cursor_hide(void);
/* fx-gamecursor2 (f5-presenter-display.md "Lease pointer"): the kernel's
 * software pointer over a present lease, for modes without a usable
 * hardware cursor and for colour pointers. display_present.c begins it with
 * the lease's framebuffer generation once the leased mode is set (indexed:
 * an 8-bpp palettised lease, whose palette it passes on), brackets its 3D
 * scanout writes with exclude/include and ends it at the revoke, before the
 * desktop's mode (end restores the pixels under it and returns the lease's
 * counters). fbdev_cursor_argb: a straight-alpha ARGB w x h (<= 32x32) shape
 * at top-left x,y (the tracker's position when armed), shown when show. */
struct fbdev_lease_cursor_stats {
    uint32_t shapes, colour, shows, hides, moves, tracked, draws, restores, excludes, errors;
    int last_error;
    bool software;
    /* fx-hlcursor: the hardware cursor's share of the same lease (until
     * then a lease whose pointer the hardware cursor showed left no record,
     * and software=1 stayed set after a two-colour shape handed it back),
     * the requests the pointer answered while a 3D client's claim was
     * parked (parked), those still refused busy (busy), the software
     * pointer's changes kept for the next possible draw (deferred), and
     * which pointer showed it at the end: 0 none, 1 software, 2 hardware. */
    uint32_t hw_shapes, hw_moves, hw_shows, hw_hides, hw_tracked, parked, busy, deferred;
    unsigned final;
    /* fx-glqual: deferred counts the times the shown page came to owe the
     * pointer (a parked 3D claim without its owner's scanout proof), once
     * per wait, not per request; paid the times a later draw settled it. */
    uint32_t paid;
    /* fx-hltrain: two-colour software pointers the hardware cursor took over
     * once the leased mode's accelerator was ready (fbdev.c lsc_promote). */
    uint32_t promoted;
    /* fx-hltrain round 2: requests for the shape the hardware cursor already
     * held (nothing hidden, loaded or shown again). */
    uint32_t hw_same;
    /* fx-hlmenu4 round 2: requests and tracker moves kept during the
     * accelerator's start instead of being refused busy (queued), and the
     * times the kept state was applied (replayed: once a start at most). */
    uint32_t queued, replayed;
    /* fx-hlmenu4 round 4 (fbdev.c lsc_queue_apply): replays of the kept
     * state refused busy and kept again (kept_busy), refused otherwise
     * (kept_lost, also in errors=), and the desktop requests answered
     * -ESTALE so that it sent its pointer again (kept_stale). */
    uint32_t kept_busy, kept_lost, kept_stale;
};
void fbdev_lease_cursor_begin(uint32_t generation, bool indexed);
void fbdev_lease_cursor_end(struct fbdev_lease_cursor_stats *out);
void fbdev_lease_cursor_palette(uint32_t generation, const uint32_t palette[256]);
void fbdev_lease_cursor_exclude(uint32_t generation);
void fbdev_lease_cursor_include(uint32_t generation);
int fbdev_cursor_argb(uint32_t generation, int32_t x, int32_t y, uint32_t w, uint32_t h, bool show,
                      const uint32_t *pixels);
/* fx-s3virge: monitor power through the active accelerator's own DPMS entry
 * point, under the presenter. -EOPNOTSUPP when there is none (or a mode
 * change or engine request is in flight): the caller uses the firmware.
 * Weak, and tested before use by display.c, so host harnesses that replace
 * fbdev need no stub. */
int display_monitor_power_native(int mode) __attribute__((weak));
/* Strictly bounded screen copy, native or synchronized software.
 * -EAGAIN requires reconstruction/presentation from the caller's RAM frame;
 * failed overlapping hardware copies may already have modified scanout. */
int fbdev_copy_to(const struct fb_device *, const struct fb_rect *, int32_t, int32_t);
/* Same production renderer for private shadow fixtures. These do not claim
 * hardware or mutate the live device. Caller owns and serializes the target;
 * metadata must describe the complete mapped allocation. */
int fbdev_present_to(const struct fb_device *dev, const struct fb_surface *src,
                     const struct fb_rect *dst);
int fbdev_fill_to(const struct fb_device *dev, const struct fb_rect *rect, uint32_t colour);
int probe_framebuffer(void);

#endif

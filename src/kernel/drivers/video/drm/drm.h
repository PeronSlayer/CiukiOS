/* SPDX-License-Identifier: MIT
 * Chip-independent, copied device-control framework for /dev/dri/card0.
 * Registered by the bound display owner's render3d backend, never probed here. */
#ifndef CIUKI_DRM_DEVICE_H
#define CIUKI_DRM_DEVICE_H
#include <ciuki/abi.h>
#include "../../../include/ciuki/ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
#include <stdint.h>
#include <stdbool.h>
struct render3d_service;
struct fb_device;
struct render3d_window;
/* fx-q3cpu round 3: CIUKI_DRM_CONTROL_REF runs in the calling thread (Linux
 * v6.1.100 drm_ioctl runs a driver ioctl in the caller's process context).
 * read copies `bytes` of the calling process's memory at `address` into
 * dst, as Linux copy_from_user: 0 or -EFAULT. The transport builds this
 * record per call; `ref` is valid only when the call's bytes are its size.
 * fx-q3cpu round 5: write is copy_to_user (src into the caller's memory at
 * address: 0 or -EFAULT), for replies a driver writes into the user memory
 * an argument names (nouveau's presumed offsets, BO_READ data). */
struct drm_user_copy {
    void *ctx;
    int (*read)(void *ctx,void *dst,uint32_t address,uint32_t bytes);
    int (*write)(void *ctx,uint32_t address,const void *src,uint32_t bytes);
};
/* fx-q3cpu round 5: a CONTROL_REF whose record is a ciuki_drm_ioctl_ref
 * (rage128, radeon, unichrome, nouveau): the transport has copied the
 * argument once into kernel memory (`argument`, `argument_bytes`, Linux
 * drm_ioctl's kdata) and copies back the driver's control_out bytes of it
 * afterwards; `ioctl` keeps the record, whose data range the driver copies
 * through `user` itself (its upstream copy_from_user/copy_to_user).
 * `record_bytes` is the size of the record read: 0, sizeof(ref) (Savage)
 * or sizeof(ioctl). */
struct drm_control_ref {
    struct ciuki_drm_cmdbuf_ref ref;
    const struct drm_user_copy *user;
    struct ciuki_drm_ioctl_ref ioctl;
    void *argument;
    uint32_t argument_bytes, record_bytes;
};
struct drm_driver {
    uint32_t id;
    /* QUERY fills info without creating a hardware client. On error, open
     * releases its partial private allocation. A failed close retains it. */
    int (*open)(struct render3d_service *,const struct ciuki_w32_render3d_args *,struct ciuki_drm_info *,void **);
    int (*close)(void *);
    int (*control)(void *,struct ciuki_w32_render3d_args *,void *,uint32_t);
    int (*transfer)(void *,uint32_t,uint32_t,void *,uint32_t,bool);
    int (*present)(void *,const struct fb_device *);
    int (*present_plane)(void *,const struct fb_device *,uint32_t);
    int (*poll)(void *);
    /* fx-glwindow, optional: the plane's copy into a window's boxes (the
     * DRI1 swap of Linux v6.1 savage_dispatch_swap, per clip box). */
    int (*present_window)(void *,const struct fb_device *,uint32_t,const struct render3d_window *);
    /* fx-q3cpu round 3, optional: CONTROL_REF (absent: EOPNOTSUPP). */
    int (*control_ref)(void *,struct ciuki_w32_render3d_args *,const struct drm_control_ref *);
    /* fx-q3cpu round 5, optional: Linux drm_ioctl's out_size. How many
     * leading bytes of a CONTROL record (or of a CONTROL_REF's argument)
     * the family's command `command` writes back to the caller, as Linux
     * copies an _IOWR/_IOR argument back (copy_to_user of kdata after the
     * handler, also after a handler error). A pure function of the command
     * and the record the caller sent; 0 or absent: nothing is copied back. */
    uint32_t (*control_out)(uint32_t command,const void *record,uint32_t bytes);
    /* fx-legacydrm, optional: DRM_IOCTL_WAIT_VBLANK (Linux v6.1.100
     * drm_wait_vblank_ioctl, DRM_UNLOCKED) on the family's installed module
     * interrupt (dri1_irq.h dri1_wait_vblank). Runs in the calling thread
     * without the service reservation, under a user reference (a close is
     * refused meanwhile). Absent or no interrupt: -EOPNOTSUPP. */
    int (*wait_vblank)(void *,struct ciuki_drm_wait_vblank *);
    /* fx-legacydrm round 5, optional: CIUKI_DRM_AGES, the family's
     * completion ages (abi.h ciuki_drm_ages) as the client would read them
     * from the device's registers in Linux. Under the service reservation,
     * never waits, never enters the 3D section. Absent: -EOPNOTSUPP. */
    int (*ages)(void *,struct ciuki_drm_ages *);
    /* fx-r300 c24 (abi.h CIUKI_DRM_BUFFERS; design f7-family-radeon-r300.md
     * 21.42), optional: the open client's layout asked again after its
     * buffers were invalidated (DRI2GetBuffers after DRI2InvalidateBuffers).
     * args as the request (width/height the drawable's current size, inside
     * the screen), info zeroed; fills the new layout. Under a user reference
     * (drm_use), like CONTROL_REF. Absent: -EOPNOTSUPP. */
    int (*buffers)(void *,const struct ciuki_w32_render3d_args *,struct ciuki_drm_info *);
    /* fx-q3submit (docs/validation/fx-q3submit.md), optional: a family whose
     * engine takes its command words through a register window (PIO, "faked
     * DMA") may keep the words the engine has no room for in kernel memory
     * (submitq.h) and return to its client instead of waiting, as a module
     * with command DMA returns once its DMA buffer is dispatched. drain
     * hands the engine the words that fit now and never waits: > 0 while
     * words still wait, 0 when none do, < 0 for a fault the driver saw (as
     * poll). The driver also hands them over at its client's own requests
     * and waits where the client needs the words in the engine (its event
     * waits, CPU transfers, presentation barrier, close); this call is for
     * the time between requests: the display worker calls it every tick
     * while it answers > 0 (drm_drain; render3d_transport.c
     * w32_render3d_drain). Under the service reservation and a user
     * reference, like poll. Absent: the family has nothing deferred. */
    int (*drain)(void *);
    /* fx-drmrender (abi.h CIUKI_DRM_RENDER_TOKEN; Linux v6.1.100 drm_drv.c
     * DRM_MINOR_RENDER, drm_file.c drm_open_helper), optional: a render
     * client, the family's file on its render minor (never master, no lease,
     * no window drawable). info: the family's layout of the request as for
     * QUERY; the private state the open returns is the client's, and close,
     * control and control_ref serve it as any client's: the family applies
     * its upstream render permission (drm_ioctl_permit, DRM_RENDER_ALLOW) and
     * refuses its private present (EACCES). drm.c sends a render client no
     * other request and clears info's front, back, color_pitch and flags.
     * NULL: the family has no render node (DRI1 and module families); the
     * OPEN answers EOPNOTSUPP. */
    int (*open_render)(struct render3d_service *,const struct ciuki_w32_render3d_args *,struct ciuki_drm_info *,void **);
    /* fx-chromerec Part 7 (review r4 finding 1), optional, appended so the
     * positional driver tables stay valid: the family whose clients hold the
     * DRI1 SAREA lock through the kernel (Linux v6.1.100 drm_lock.c) names
     * the CONTROL/CONTROL_REF command of its client's DRM_IOCTL_UNLOCK and
     * releases that lock for the client's private state. Linux registers
     * DRM_IOCTL_DEF(DRM_IOCTL_UNLOCK, drm_legacy_unlock, DRM_AUTH): no device
     * state refuses the holder's release. drm_holder_unlock calls it with the
     * family's 8-byte drm_lock record after the file identity, ahead of every
     * lease, drawable, pause, generation and qualification gate; the family
     * checks the record and that the context is the lock's holder. 0/NULL:
     * the family's clients do not take a kernel DRI lock. */
    uint32_t unlock_command;
    int (*unlock)(void *,const void *record,uint32_t bytes);
};
/* fx-drmrender: the client table (render3d_service drm and drm_render).
 * Linux v6.1.100 keeps one struct drm_file per open of a minor
 * (drm_file.c drm_open_helper); the primary client keeps the semantics it
 * had as the only client, and the render clients of abi.h
 * CIUKI_DRM_RENDER_TOKEN sit beside it:
 *  - the family's device is reserved at the first open of any client and
 *    released at the last close (drm_file.c drm_open: dev->open_count,
 *    drm_release -> drm_lastclose), so the backend's reserve/unreserve run
 *    once for all of them;
 *  - a render client is never the lease holder: present, scanout, mode set,
 *    transfers, buffers, vblank and ages answer EACCES; CONTROL and
 *    CONTROL_REF go to the family driver, whose upstream permission applies;
 *  - a render client closes at its CLOSE, when its process is gone
 *    (drm_reap, the transport's liveness: drm_release of a process's files),
 *    and at the service's teardown or an owner's stop (drm_close_excluded,
 *    drm_close_service); the primary's CLOSE, revoke, reap or desktop yield
 *    never touches it; a generation change keeps it
 *    only where the backend keeps the device's client state (lease_epoch,
 *    drm_carry), otherwise the family's stop closes it with the service
 *    (nouveau61, vmwgfx, radeon), except i915 without the KMS provider,
 *    whose stop refuses (EBUSY) while a client keeps the engine handed:
 *    there a mode change waits for every render client to close;
 *  - a render client reserves the device as any first open does: on a
 *    family whose reserve binds its module (i915 and radeon without the
 *    KMS provider, vmwgfx) each capability probe loads the module and its
 *    close unloads it, where Linux keeps the module loaded; the render
 *    OPEN also runs render3d_native_prepare, so nouveau61's first probe of
 *    a generation binds the board;
 *  - a render client's ioctl, waits included, holds the service
 *    reservation and the layer for its duration, as the lease holder's does;
 *  - the lifetime exclusion and user references of the primary cover the
 *    render clients too (one closer at a time, never beside a user).
 * drm_clients_open: any client (primary or render) is open; a read without
 * a reference (the caller holds the service reservation). drm_render_count:
 * the render clients open, under the same rule. */
bool drm_clients_open(const struct render3d_service *);
unsigned drm_render_count(const struct render3d_service *);
/* fx-q3submit: the open client's drain (above) with the reap's client
 * checks; 0 without a client, without the hook or while a close, an OPEN or
 * a teardown is at work. A fault quarantines the service as a failed poll
 * does (drm_reap). The caller holds the service reservation. */
int drm_drain(struct render3d_service *);
/* The open client's family has the hook (a read under the reservation). */
bool drm_drains(const struct render3d_service *);
/* fx-glwindow: PRESENT_WINDOW of the caller's client, boxes already placed
 * and clipped to the screen by the caller (core/display_drawable.c). */
int drm_present_window(struct render3d_service *,uint32_t,struct ciuki_w32_render3d_args *,
                       const struct fb_device *,const struct render3d_window *);
/* fx-gpuhist round 25 (lead decision 5, replacing round 24's refusal at OPEN) and round 26 (lead decision 2): a
 * family's 16-bit client (render3d_backend drm_window_x1r5g5b5: x1r5g5b5 for Riva 128 and ViRGE, r5g6b5 for every
 * other family) presented on a 16 bpp desktop of the other layout (fb green_size 5 or 6; user32 reports a 5:5:5
 * desktop as 16 bpp, so only the kernel can tell) is converted as the X server's pixman composite does (drm.c). Round
 * 26: the conversion is the family's copy. When drm_frame_conversion(fb, the family's layout) is not
 * DRM_CONVERT_NONE, the family's PRESENT, PRESENT_PLANE and PRESENT_WINDOW (a repaint and an ASYNC copy too) wait for
 * their engine to finish the frame and call drm_convert_copy instead of the engine copy: the frame's plane is read
 * once through the family's CPU view of it and the screen is written once, so no unconverted pixel reaches the screen
 * and the screen is never read back. drm.c does nothing after the family's copy.
 * drm_convert_copy: rect[i] = {source x, y in the plane, destination x, y on the screen, width, height} (the layout of
 * drm_window_rects), at most R3D_WINDOW_BOXES; every rectangle is checked first (non-empty, inside the screen, its
 * source rows inside plane_bytes at plane_pitch) and -EINVAL writes nothing; -EOPNOTSUPP without a linear scanout
 * mapping (fb->mapped; a RAM shadow, fb->windowed, is refused). The pure per-pixel functions are exported for the
 * tests; drm_present_conversion is drm_frame_conversion for the service's bound family. */
/* fx-d3d89 round 4 (lead decision 3): a drawable's colour bits (16 or 32) are the screen's depth; a 15 bpp
 * (X1R5G5B5) screen is a 16-bit one, its 5:5:5/5:6:5 difference being the family's converting copy above. OPEN
 * refuses another pair for every family (drm.c, -EOPNOTSUPP, no quarantine: a request the device never saw is
 * not a device fault, driver rule 1); no family converts between 16 and 32 bits. */
CKM_EXPORT bool drm_depth_matches(const struct fb_device *,uint32_t);
#define DRM_CONVERT_NONE 0u
#define DRM_CONVERT_0565_TO_1555 1u
#define DRM_CONVERT_1555_TO_0565 2u
CKM_EXPORT uint16_t drm_pixel_0565_to_1555(uint16_t);
CKM_EXPORT uint16_t drm_pixel_1555_to_0565(uint16_t);
CKM_EXPORT unsigned drm_frame_conversion(const struct fb_device *,bool frame_x1r5g5b5);
CKM_EXPORT unsigned drm_present_conversion(const struct render3d_service *,const struct fb_device *);
CKM_EXPORT int drm_convert_copy(const struct fb_device *,const volatile void *plane,uint32_t plane_pitch,uint64_t plane_bytes,
                                const uint32_t (*rect)[6],unsigned count,unsigned mode);
/* fx-q3scanout (owner decision 2026-12-04, docs/validation/fx-q3scanout.md): the exclusive full-screen front buffer.
 * In Windows the primary surface of an exclusive full-screen application is the visible screen, and in DRI1 the front
 * buffer is the screen (the DDX places it at the framebuffer's offset; the kernel module's swap copies the back
 * buffer there once a frame). CiukiOS gives every DRI1 client private planes, so a lease's frame used to cost two
 * full-screen engine copies: the module's swap into the private front plane and the family's PRESENT copy of that
 * plane to the scanout. The contract every family follows for the client of an exclusive full-screen lease:
 *  - admission is common: render3d_service.screen_lease during the client's OPEN (drm_screen_lease: the present
 *    lease's own dispatch, not a window drawable nor the desktop's client; the leased mode's size and pixel format
 *    on a linear scanout; no 16-bit layout conversion). A family never widens it.
 *  - a family whose module flips (CIUKI_DRM_INFO_PAGE_FLIP: rage128, radeon) already scans its planes out and
 *    copies nothing; a family whose swap is a copy (Savage) points that copy's destination at the scanout
 *    (the swap becomes back plane -> screen, upstream's own target) and its PRESENT publishes without a copy.
 *    Mesa and the client's layout do not change; the private front plane stays allocated.
 *  - PRESENT keeps every duty but the copy: the lease and generation proof, the wait that bounds the frames in
 *    flight, the guard samples, the frame and first-frame records (core/display_present.c counts the same request).
 *  - whatever else names the front buffer follows it: CPU reads and writes of CIUKI_DRM_FRONT address the scanout;
 *    before the family's 3D engine renders into the front buffer, or the plane is presented into a window, the
 *    scanout's pixels are copied into the private plane and the client continues with two copies.
 *  - the family proves the scanout again at every swap (lease generation, geometry, layout) and treats each such
 *    batch as a write of the visible screen (hang range, the desktop's CPU presents and the lease's software
 *    pointer through a parked claim: fbdev_render3d_park_screen, fbdev_render3d_scanout_written).
 *  - a family without the route keeps its private front and its copy: nothing changes for it. */
CKM_EXPORT bool drm_screen_lease(const struct fb_device *fb,bool lease,bool desktop,uint32_t width,uint32_t height,
                                 uint32_t bits,bool frame_x1r5g5b5);
/* fx-gpuhist round 24 (lead decision 4): the admission every window present
 * of a family whose client planes have the window's size shares (the DRI1
 * swap of the classic drivers, one engine copy per cliprect: Linux v6.1
 * drivers/gpu/drm/mga/mga_state.c mga_dma_swap, r128_state.c
 * r128_cce_dispatch_swap, radeon_state.c radeon_cp_dispatch_swap, i810_dma.c
 * i810_dma_dispatch_swap, savage_state.c savage_dispatch_swap, via
 * through the DDX, mach64_state.c mach64_dma_dispatch_swap). Every box is
 * non-empty, inside the screen (fb) and inside the window, whose client
 * area of width x height starts at w->x,w->y; at most R3D_WINDOW_BOXES.
 * Count 0 (nothing visible, the desktop's finish) is admitted. A box's
 * source in the plane is (x1 - w->x, y1 - w->y). -EINVAL otherwise. */
CKM_EXPORT int drm_window_boxes_check(const struct render3d_window *w,const struct fb_device *fb,uint32_t width,uint32_t height);
/* fx-gpuhist round 24: the copies of admitted boxes (drm_window_boxes_check
 * returned 0): rect[i] = {source x, source y in the plane, destination x, y on
 * the screen, width, height}, one per box; returns w->count. */
CKM_EXPORT unsigned drm_window_rects(const struct render3d_window *w,uint32_t (*rect)[6]);
/* fx-d3dsav round 5: true when the bound family has a DRM driver without
 * present_window, so a window drawable's OPEN must be refused (the window's
 * swaps could never reach the screen): core/display_drawable.c. False with
 * no DRM driver at all (drm_dispatch refuses that OPEN itself). */
bool drm_window_open_refused(const struct render3d_service *);
/* fx-gpuhist round 19 (decision 1): true when the bound family's backend takes the window's
 * boxes before a CONTROL (render3d_backend drm_window_clip, kept out of struct drm_driver so the many
 * positional driver tables stay valid); and the hand-over itself, with the
 * same client checks as drm_present_window (the caller's client, the drawable
 * token, the generation). -EACCES, -EOPNOTSUPP without the hook. */
/* fx-chromefin part 9: with a request, the backend's optional
 * drm_window_clip_wanted narrows it to the requests its clip binds; NULL
 * asks whether the family takes a clip at all. */
bool drm_window_clip_wanted(const struct render3d_service *,const struct ciuki_w32_render3d_args *);
int drm_window_clip(struct render3d_service *,uint32_t,const struct ciuki_w32_render3d_args *,const struct render3d_window *);
int drm_dispatch(struct render3d_service *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *,bool);
/* fx-legacydrm round 5 (abi.h CIUKI_DRM_INFO_PAGE_FLIP): drm_dispatch for a
 * caller whose authority is the present lease itself (display_present.c
 * display_present_drm_control, checked by the caller): an OPEN of the
 * leased mode's size and format may be laid out for the module's page flip
 * (render3d_service flip_lease). Window drawables and the desktop's token
 * keep drm_dispatch. */
int drm_dispatch_lease(struct render3d_service *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *);
/* fx-legacydrm: CIUKI_DRM_WAIT_VBLANK of the caller's client (not the
 * desktop's). The caller holds what keeps the service alive (the transport's
 * reservation); drm_wait_vblank takes a user reference, checks the client,
 * then calls unlocked(ctx) exactly once (the caller releases the reservation
 * there, as Linux runs a DRM_UNLOCKED ioctl without drm_global_mutex) and
 * sleeps in the driver's wait_vblank. -EACCES for another client or a
 * service being torn down, -EOPNOTSUPP without the driver's wait. */
int drm_wait_vblank(struct render3d_service *,uint32_t pid,const struct ciuki_w32_render3d_args *,
                    struct ciuki_drm_wait_vblank *,void (*unlocked)(void *),void *ctx);
/* fx-legacydrm round 5: CIUKI_DRM_AGES of the caller's client (not the
 * desktop's), under the caller's service reservation: the client's checks of
 * drm_wait_vblank, then the driver's ages on a zeroed record. -EACCES for
 * another client, -EOPNOTSUPP without the driver's ages. */
int drm_ages(struct render3d_service *,uint32_t pid,const struct ciuki_w32_render3d_args *,struct ciuki_drm_ages *);
/* fx-q3cpu round 5: the bytes of a CONTROL record (or CONTROL_REF
 * argument) to copy back to the caller after the control (control_out). */
uint32_t drm_control_out(const struct render3d_service *,uint32_t,const void *,uint32_t);
/* fx-chromerec Part 7 (review r4 finding 1): the holder's own DRI1 lock
 * release. The transport calls it first for every CONTROL/CONTROL_REF, with
 * the reservation held and the same data/bytes it would give drm_dispatch.
 * DRM_HOLDER_UNLOCK_NONE: not the bound family's unlock_command (the caller
 * routes the request as before). Otherwise the answer of the release, which
 * needs only the file's identity (pid, token, handle and its original or
 * current generation, as drm_kept_generation and CLOSE after ABORT) and a
 * user reference: -EBUSY while a close/OPEN/teardown holds the lifetime
 * exclusion (the file's close releases its own lock, drm_legacy_lock_release),
 * -EACCES for no such file, else the family's unlock. No lease, drawable,
 * pause (drm_paused, recovery), admission, generation or qualification gate
 * applies: releasing the lock grants no authority. */
#define DRM_HOLDER_UNLOCK_NONE 1
int drm_holder_unlock(struct render3d_service *,uint32_t pid,const struct ciuki_w32_render3d_args *,void *,uint32_t);
/* The display worker's reap: the primary client is polled while its lease
 * (lease_live(pid, token, generation)) is live and closed once it is not;
 * fx-drmrender: each render client is closed once lease_live(pid,
 * CIUKI_DRM_RENDER_TOKEN, generation) is false (its process is gone), and
 * with no primary client the first render client's driver is polled (the
 * family's polled progress, as the primary's poll). */
void drm_reap(struct render3d_service *,bool (*)(uint32_t,uint32_t,uint32_t));
/* fx-r300 c23 (design 21.37, the lease epoch of the shared 3D lease core).
 * A client opened while the backend answered a nonzero lease_epoch keeps
 * the generation it opened with (its origin: every request it sends names
 * it) and that epoch. With the service reservation held and the display's
 * frame at `generation`:
 *  drm_carry: the service's client is a kept application client (not the
 *   desktop's), the backend still answers its epoch and no render3d
 *   context is live: DRM_CARRY_MOVED when the backend qualifies
 *   `generation` (the service and the client move to it), DRM_CARRY_PARKED
 *   while it does not yet (the device is away: the service keeps its own
 *   generation and the client waits); DRM_CARRY_NONE otherwise (the
 *   caller closes the service as at any generation change). Takes the
 *   lifetime exclusion: -EBUSY, nothing changed, while another holder has
 *   it (the caller asks again at its next request or poll).
 *  drm_kept_generation: the generation the request is checked with: the
 *   client's current one when the request names the kept client (pid,
 *   token, handle) by its origin or current generation; 0 otherwise.
 *  drm_client_kept: the service's client is such a kept client and the
 *   backend still answers its epoch. */
enum { DRM_CARRY_NONE, DRM_CARRY_PARKED, DRM_CARRY_MOVED };
int drm_carry(struct render3d_service *,uint32_t generation);
uint32_t drm_kept_generation(struct render3d_service *,uint32_t pid,const struct ciuki_w32_render3d_args *);
bool drm_client_kept(struct render3d_service *);
/* fx-q3exit: the client's close under the DRM lifetime exclusion
 * (render3d_service drm_exclusive): drm_close_service takes it (-EBUSY when
 * another holder has it); drm_close_excluded is for a holder (render3d_close).
 * -EBUSY while a user still reads the client; a failed driver close keeps it.
 * fx-drmrender: both close every client of the device, the render clients
 * first and the primary last; the first refusal leaves the rest open. */
int drm_close_service(struct render3d_service *);
CKM_EXPORT int drm_close_excluded(struct render3d_service *);
/* fx-revokebusy: the client transactions (OPEN, CLOSE, the reap's close, the
 * desktop yield, drm_close_service) holding a service's lifetime exclusion
 * now, over all services; *started (optional) numbers every transaction
 * begun since boot. Atomic reads, no lock: callable in any context. fbdev.c
 * declares it weak (a mode change waits for it before its admission). */
uint32_t drm_transactions(uint32_t *started);
/* fx-q3exit round 3: read under a user reference (false while the exclusion
 * is held: a close, an OPEN or a teardown at work). */
bool drm_client_owned(struct render3d_service *,uint32_t);
/* For a caller inside a request of the client only (a user already). */
CKM_EXPORT uint32_t drm_client_pid(const struct render3d_service *);
/* fx-kmod K2 (KM10.4 step 1, KM10.7.1): an application's client is open
 * (not the desktop's own), or a client transaction holds the exclusion: the
 * display module's unbind query answers busy_3d. No side effect. */
bool drm_client_foreign(struct render3d_service *);
/* fx-kmod KM10.7 rule 2: the client's `driver` and `private` that lie in
 * [lo, hi) (0-2). The caller keeps the client alive (drm.c). */
unsigned drm_client_references(const struct render3d_service *,uint32_t lo,uint32_t hi);
/* fx-anim3d: the client is the desktop's animation client; close it so
 * another client or a hardware context can have the device (0: none left;
 * fx-q3exit round 3: -EBUSY while another holder has the exclusion). */
/* Exported for UNICHROM.CKM: unichrome/mesa_owner.c (fx-chromefin part 7)
 * asks it before a lease or a direct present, as drm_client_pid; without
 * the marker the module stage refused the import (fx-vialand, and
 * fx-chromeh6 part 3 independently). */
CKM_EXPORT bool drm_client_desktop(struct render3d_service *);
int drm_yield_desktop(struct render3d_service *,const char *why);
/* The yields so far and the last one (the transport writes the record). */
struct drm_desktop_yields { uint32_t count, pid; int error; const char *why; };
void drm_desktop_yields(struct drm_desktop_yields *);
#endif

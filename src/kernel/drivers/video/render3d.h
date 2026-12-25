/* Kernel-internal native renderer interface. No syscall/SDK ABI.
 * Trusted adapters copy user bytes and run ALL entries on the display worker.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_RENDER3D_INTERNAL_H
#define CIUKI_RENDER3D_INTERNAL_H
#include <stdint.h>
#include "../../include/ciuki/ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
#include <stddef.h>
#include <stdbool.h>
#include <ciuki/abi.h>

#define R3D_CONTEXTS 32u
#define R3D_RESOURCES 256u
#define R3D_JOBS 4u
#define R3D_JOB_BYTES 65536u
#define R3D_VERTICES 768u
#define R3D_RAM_LIMIT (32u * 1024u * 1024u)
#define R3D_MAX_SIZE 1024u
#define R3D_PIXEL_BUDGET 65536u
#define R3D_TEXTURED CIUKI_R3D_TEXTURED
#define R3D_CLEAR_COLOR CIUKI_R3D_CLEAR_COLOR
#define R3D_CLEAR_DEPTH CIUKI_R3D_CLEAR_DEPTH
#define R3D_DEPTH_TEST CIUKI_R3D_DEPTH_TEST
#define R3D_DEPTH_WRITE CIUKI_R3D_DEPTH_WRITE
#define R3D_COPY CIUKI_R3D_COPY
#define R3D_FEATURES 63u
#define R3D_TEXTURE1 CIUKI_R3D_TEXTURE1
#define R3D_ALL_FEATURES 511u
/* fx-q3-savage: wire v4 scissor. Not in R3D_ALL_FEATURES: a backend claims
 * it explicitly (R3D_WIRE_FEATURES); render3d draws it on the scalar path
 * for every other backend under R3D_AUTO. */
#define R3D_SCISSOR CIUKI_R3D_SCISSOR
#define R3D_WIRE_FEATURES (R3D_ALL_FEATURES|R3D_SCISSOR)
#define R3D_STENCIL_TEST CIUKI_R3D_STENCIL_TEST
#define R3D_CLEAR_STENCIL CIUKI_R3D_CLEAR_STENCIL
#define R3D_DEPTH_FLAGS (R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_STENCIL_TEST|R3D_CLEAR_STENCIL)
#define R3D_REFS 5u
#define R3D_MIPS 11u

/* Zero state preserves the f7-02 minimum. Public wire ordinals have one source. */
enum render3d_compare {
    R3D_LESS = CIUKI_R3D_LESS,
    R3D_NEVER = CIUKI_R3D_NEVER,
    R3D_ALWAYS = CIUKI_R3D_ALWAYS,
    R3D_EQUAL = CIUKI_R3D_EQUAL,
    R3D_LEQUAL = CIUKI_R3D_LEQUAL,
    R3D_GREATER = CIUKI_R3D_GREATER,
    R3D_NOTEQUAL = CIUKI_R3D_NOTEQUAL,
    R3D_GEQUAL = CIUKI_R3D_GEQUAL
};
enum render3d_blend {
    R3D_ONE = CIUKI_R3D_ONE,
    R3D_ZERO = CIUKI_R3D_ZERO,
    R3D_SRC_ALPHA = CIUKI_R3D_SRC_ALPHA,
    R3D_INV_SRC_ALPHA = CIUKI_R3D_INV_SRC_ALPHA,
    R3D_DST_COLOR = CIUKI_R3D_DST_COLOR,
    R3D_SRC_COLOR = CIUKI_R3D_SRC_COLOR,
    R3D_INV_DST_COLOR = CIUKI_R3D_INV_DST_COLOR,
    R3D_INV_SRC_COLOR = CIUKI_R3D_INV_SRC_COLOR,
    R3D_DST_ALPHA = CIUKI_R3D_DST_ALPHA,
    R3D_INV_DST_ALPHA = CIUKI_R3D_INV_DST_ALPHA
};
enum render3d_combine {
    R3D_MODULATE = CIUKI_R3D_MODULATE,
    R3D_REPLACE = CIUKI_R3D_REPLACE,
    R3D_ADD = CIUKI_R3D_ADD,
    R3D_DECAL = CIUKI_R3D_DECAL
};
enum render3d_filter {
    R3D_NEAREST = CIUKI_R3D_NEAREST,
    R3D_BILINEAR = CIUKI_R3D_BILINEAR,
    R3D_NEAREST_MIP = CIUKI_R3D_NEAREST_MIP,
    R3D_BILINEAR_MIP = CIUKI_R3D_BILINEAR_MIP,
    R3D_TRILINEAR = CIUKI_R3D_TRILINEAR
};
enum render3d_format {
    R3D_ARGB8888 = CIUKI_R3D_TEX_ARGB8888,
    R3D_RGBA8888 = CIUKI_R3D_TEX_RGBA8888,
    R3D_RGB565 = CIUKI_R3D_TEX_RGB565,
    R3D_ARGB4444 = CIUKI_R3D_TEX_ARGB4444,
    R3D_L8 = CIUKI_R3D_TEX_L8,
    R3D_A8 = CIUKI_R3D_TEX_A8
};
#define render3d_sampler ciuki_r3d_sampler
#define render3d_state ciuki_r3d_state
struct render3d_texture_image {
    const void *pixels;
    size_t bytes;
    uint32_t pitch;
};
struct render3d_texture_desc {
    uint32_t format, width, height, levels;
    struct render3d_texture_image image[R3D_MIPS];
};

enum render3d_policy { R3D_AUTO, R3D_SOFTWARE, R3D_HARDWARE_REQUIRED };
enum render3d_kind {
    R3D_COLOR = CIUKI_R3D_RESOURCE_COLOR,
    R3D_D16 = CIUKI_R3D_RESOURCE_D16,
    R3D_TEXTURE = CIUKI_R3D_RESOURCE_TEXTURE,
    R3D_LINEAR_COLOR = CIUKI_R3D_RESOURCE_LINEAR_COLOR,
    R3D_D24S8 = CIUKI_R3D_RESOURCE_D24S8,
    R3D_COLOR565 = CIUKI_R3D_RESOURCE_COLOR565,
    R3D_LINEAR565 = CIUKI_R3D_RESOURCE_LINEAR565
};
static inline uint32_t render3d_pack565(uint32_t p)
{ return ((p>>8)&0xf800)|((p>>5)&0x7e0)|((p>>3)&31); }
static inline uint32_t render3d_expand565(uint32_t p)
{
    unsigned r=p>>11&31,g=p>>5&63,b=p&31;
    return 0xff000000u|((r<<3|r>>2)<<16)|((g<<2|g>>4)<<8)|(b<<3|b>>2);
}
enum render3d_status { R3D_SOFTWARE_ONLY, R3D_NOT_IMPLEMENTED, R3D_UNQUALIFIED };
struct render3d_backend;
/* Potential features are research metadata, NEVER application capabilities. */
struct render3d_family {
    enum render3d_status status;
    unsigned potential_units, potential_texture_size;
    const struct render3d_backend *(*backend)(void);
};
struct render3d_caps {
    uint32_t version, features, hardware_features, max_size, texture_units;
    uint32_t ring_bytes, max_job_bytes, max_jobs, ram_budget;
    uint32_t hardware_max_size;
    uint32_t texture_heap_bytes;
};
/* Screen X/Y Q16.16 [0,1024]; normalized Z Q0.16 [0,65535];
 * D24S8 uses normalized Z 0..16777215 instead;
 * reciprocal W Q16.16 [1/256,256]; U/V Q16.16 [-16,16].
 * RGBA is packed 0xAARRGGBB. No kernel FP or implicit API-origin conversion. */
#define render3d_vertex ciuki_r3d_vertex
/* Typed, fully copied list. Unknown bits and nonzero unused vertices fail.
 * Zero state selects D16 LESS, Gouraud, nearest/clamp, MODULATE.
 * texture/vertices.u,v select stage 0; texture1/uv1 select stage 1.
 * flat_color is explicit per triangle, independent of provoking-vertex rules.
 * COPY copies to an owned offscreen presentation buffer, never scanout. */
#define render3d_request ciuki_r3d_draw
/* sequence orders the device; ordinal is a consecutive context receipt.
 * Completed receipts remain queryable after ring reuse without retaining
 * unbounded jobs. Completed identity is generation + owned context + ordinal;
 * sequence is then informational (ignored, including zero). Pending receipts
 * require the exact queued sequence/ordinal pair. No exact completed pair
 * authentication is promised. Context/process ownership is always checked. */
struct render3d_fence {
    uint32_t generation, context;
    uint64_t sequence, ordinal;
};
struct render3d_extent { uint32_t first, bytes; };
struct render3d_resource {
    uint32_t handle, kind, width, height, pitch, bytes, offset, reserved;
    uint32_t references;
    uint32_t copied_from; /* Invalidate when the completed tiled source changes. */
    /* stale: the resident device copy is newer than the canonical shadow
     * (backends with download only); the shadow is synchronized on demand. */
    bool live, pending_free, hardware, resident, stale;
    /* fx-q3-savage: accesses of a sliced CPU transfer already done (an
     * upload toward residency, or a download of a stale attachment). A
     * slice that reaches the transfer bound keeps it and returns -EAGAIN;
     * the next slice resumes. Zero whenever the copy in flight changes. */
    uint32_t transferred;
    uint32_t format, levels, level_offset[R3D_MIPS];
    uint64_t last_use;
    void *shadow;
    /* fx-glperf2: where a linear presentation front's pixels are when its
     * device copy was not executed (render3d_backend.present_copy). NONE:
     * in its own VRAM (or shadow). DEFERRED: still in the copied_from
     * colour target, copied on demand. SCANOUT: presented directly from
     * that target; the pixels are the screen's (Linux DRI1 front buffer). */
    uint8_t front;
};
enum { R3D_FRONT_NONE, R3D_FRONT_DEFERRED, R3D_FRONT_SCANOUT };
struct render3d_failed_receipt {
    struct render3d_failed_receipt *next;
    uint64_t first, last;
    int result;
};
struct render3d_context {
    uint32_t handle, process, generation, queued;
    enum render3d_policy policy;
    uint64_t submitted, completed;
    uint64_t ordinal_submitted, ordinal_completed;
    uint64_t recovery_failed_first, recovery_failed_last;
    struct render3d_failed_receipt *recovery_receipts;
    int recovery_failed_error;
    int failure;
    bool live, hardware, dying;
    struct render3d_resource *resources;
};
struct render3d_job {
    uint32_t context, row, triangle, phase, column;
    struct render3d_fence fence;
    int result;
    bool occupied, complete;
    bool software;
};
struct fb_device;
struct render3d_service;
struct render3d_host;
/* Hooks share the display driver's existing owner: enter takes presenter,
 * then engine. leave reverses the order. Never allocate, persist or log
 * under them. qualification is read-only and generation-specific.
 * validate/layout have NO side effects. execute emits one bounded slice,
 * flush/idle prove completion, error quarantines the same 2D owner. */
struct drm_driver;
/* fx-glwindow: a windowed swap's placement and visible screen boxes. */
#define R3D_WINDOW_BOXES 32u
struct render3d_window {
    int32_t x, y;
    unsigned count;
    struct { int32_t x1, y1, x2, y2; } box[R3D_WINDOW_BOXES];
    /* fx-anim3d round 3 (lead decision 2026-11-22 11:32 item 1), the
     * desktop's own client only (display_drawable.c PRESENT_BOXES):
     * R3D_WINDOW_ASYNC, on the retained ring (present_overlap) the copies
     * are queued and present_window returns 1 at once, the claim parked
     * with them in flight (one frame in flight: the next presentation waits
     * for this one first, as Mesa savageSwapBuffers' lastSwap);
     * R3D_WINDOW_FINISH with no box, wait for everything the client queued
     * and give the engine back (savage3d_mesa_sync); R3D_WINDOW_RELEASE, a
     * synchronous copy also gives the engine back when it completed (the
     * desktop draws with the CPU next). Round 4 (lead decision 2026-11-22
     * 17:40 item 6): every windowed DRM client's swap and repaint is
     * R3D_WINDOW_RELEASE too, so another process's windowed GL swap never
     * leaves the claim parked in front of the desktop's presents.
     * 0: the windowed swap of before (render3d contexts). */
    unsigned flags;
};
#define R3D_WINDOW_ASYNC 1u
#define R3D_WINDOW_FINISH 2u
#define R3D_WINDOW_RELEASE 4u
/* fx-gpuhist round 22: set by the desktop's exposure repaint (display_drawable_repaint) and by nothing else: the copy shows the
 * LAST COMPLETED frame again. A family whose windowed session has one picture, the back plane (Riva 128, ViRGE), skips it
 * (-EAGAIN) while that plane holds a frame the client has started to overwrite; the client's own swap follows and shows the
 * next frame whole, as the render3d path always did ("a frame the client already started to overwrite has no completed-copy
 * receipt and is skipped"). The client's swap never has this flag. */
#define R3D_WINDOW_REPAINT 8u
struct render3d_backend {
    const struct drm_driver *drm;
    uint32_t features;
    bool (*qualified)(void *, uint32_t);
    int (*layout)(void *, struct render3d_resource *);
    int (*validate)(void *, const struct render3d_request *, struct render3d_resource *const [R3D_REFS]);
    int (*enter)(void *);
    void (*leave)(void *);
    int (*execute)(void *, const struct render3d_request *,
                   struct render3d_resource *const [R3D_REFS]);
    int (*idle)(void *);
    void (*quarantine)(void *);
    /* Optional owner attachment for the internal native consumer. */
    int (*attach)(struct render3d_service *, const struct render3d_host *, uint32_t);
    uint32_t max_size;
    void (*detach)(struct render3d_service *, void *);
    uint32_t (*texture_pool_bytes)(void *);
    const struct ciuki_r3d_caps *capabilities;
    void (*query_caps)(void *, struct ciuki_r3d_caps *);
    /* fx-d3d89 round 4 (lead decision 2), optional: rewrites a qualified
     * query_caps snapshot to what the family's system OpenGL renders (its
     * Mesa DRM driver, .drm) where that differs from the native encoder:
     * depth_formats and color_formats only. Answers a QUERY with
     * CIUKI_R3D_QUERY_SYSTEM_GL (abi.h); NULL: the encoder's formats are
     * the system OpenGL's. */
    void (*system_gl_caps)(void *, struct ciuki_r3d_caps *);
    uint32_t resident_bytes; /* Backend-owned staging charged to the ceiling. */
    /* First/last hardware context: revocable owner heap, outside execution. */
    int (*prepare)(uint32_t); /* Optional short mode check before lease publication. */
    /* fx-glqual, optional, read-only (no pin, no qualification start, no
     * state change): the 3D admission of this current mode generation is
     * still in progress (its 2D activation, the owner's cached revalidation
     * or its boot qualification) and nothing has refused it. A metadata
     * QUERY then answers EBUSY instead of an unqualified record.
     * fx-hlpanic: it may sleep. The owners read the 2D refusal under the
     * fbdev presenter kmutex (fbdev_render3d_mode_refused): thread context
     * with interrupts enabled only, never inside an irq_save section (T23
     * upd12r boot 73: "sync: blocking operation outside thread context"). */
    bool (*admission_pending)(uint32_t);
    int (*reserve)(void *);
    void (*unreserve)(void *);
    int (*scanout)(void *, const struct render3d_resource *, const struct fb_device *);
    /* Optional, inside enter/leave: copy one resident attachment's device
     * pixels into its canonical shadow (bounded, may yield the presenter).
     * A backend with download leaves attachments device-resident after
     * execute; one without it keeps every shadow current in execute. */
    int (*download)(void *, struct render3d_resource *);
    /* fx-glwindow, optional, inside enter/leave: the scanout copy of a
     * windowed swap (DRI1 savage_dispatch_swap): the source placed with its
     * top-left pixel at (x,y) on the framebuffer, copied only inside the
     * given screen boxes. render3d_scanout_window has already clipped every
     * box to the framebuffer and to the placed source. A backend that queues
     * the copy (fx-glperf2 retained ring) returns only once it completed:
     * the desktop may draw where a withdrawn box was as soon as it returns.
     * A windowed swap leaves a deferred front (present_copy) deferred: the
     * screen holds only its visible boxes, so capture cannot restore it. */
    int (*scanout_window)(void *, const struct render3d_resource *, const struct fb_device *,
                          const struct render3d_window *);
    /* fx-glperf2, optional (one copy per frame): with present_copy a pure
     * COPY job to a resident linear front completes without device access
     * (front=DEFERRED) and the scanout presents its colour source directly.
     * Inside enter/leave: present_copy executes the deferred copy (source
     * to front); capture copies the leased scanout rectangle back into a
     * front presented directly (-EOPNOTSUPP: the scanout is no longer this
     * generation's, the pixels are undefined). maintain runs at every
     * render3d_step outside enter/leave (retires a retained submission
     * claim); an error is a device loss. */
    int (*present_copy)(void *, const struct render3d_resource *, struct render3d_resource *);
    int (*capture)(void *, struct render3d_resource *);
    int (*maintain)(void *);
    /* fx-savagefam, optional: the DRM client path's admission when it is
     * wider than the native contexts' (qualified). The Savage owner admits
     * the Savage3D/MX and Savage4-family chips for the upstream Mesa/Linux
     * stack only, not for its native encoder. NULL: qualified serves both. */
    bool (*drm_qualified)(void *, uint32_t);
    /* fx-r300 c23 (docs/design/f7-family-radeon-r300.md 21.37, a listed
     * change of the shared 3D lease core), optional, read-only, no side
     * effect: the lifetime of the device's client state, nonzero while a
     * DRM client opened now would keep its file across a display generation
     * change, the same value across a hand-back that keeps the module (a
     * VT switch: Linux keeps the drm_file open), another value (or 0) once
     * that state is gone (the module unloaded, the server restarted). A
     * client opened under epoch E survives the frame's new generations while
     * the device still answers E (drm.c drm_carry; the transport routes its
     * requests meanwhile). NULL or 0: every generation change ends it, as
     * before. */
    uint32_t (*lease_epoch)(void *);
    /* fx-gpuhist round 19 (decision 1), optional: the windowed DRM client's clip authority, as DRI1 took
     * cliprects from the X server's SAREA. Called before every CONTROL/CONTROL_REF request of a window
     * drawable's client (never of the lease's or the desktop's) with the drawable's visible boxes in screen
     * pixels (core/display_drawable.c place(): boxes already clipped to the screen; count 0 when nothing of
     * the window is visible or the desktop may not draw) and with the drawable lock held until the request
     * returned, so the stream the family verifies and executes meets the boxes the desktop published. The
     * family's verifier enforces them for that request; an error refuses it. Absent: the family's CONTROL
     * is not clip-bound. */
    int (*drm_window_clip)(void *, const struct render3d_window *);
    /* fx-chromefin part 9, optional: the requests drm_window_clip binds. NULL: every CONTROL/CONTROL_REF
     * (the families above); otherwise only a request it accepts runs under the drawable lock with a clip
     * (UniChrome: the XvMC CONTROL_REF, whose PRESENT is clip-bound; its Mesa stream is not). */
    bool (*drm_window_clip_wanted)(const struct ciuki_w32_render3d_args *);
    /* fx-gpuhist round 24, optional: the family's 16-bit DRM window client renders X1R5G5B5 (Riva 128, ViRGE);
     * false: R5G6B5 (every other family). Its present copies without conversion; on a 16 bpp desktop of the other
     * layout the family's copy converts the frame (round 26, drm.h drm_convert_copy). */
    bool drm_window_x1r5g5b5;
    /* Optional owner-authorized recovery after a completed hardware reset.
     * Called by native_refresh under the worker's service reservation,
     * outside presenter ownership. It must prove all old writers stopped
     * before reset_retire, and may arrange fresh background admission.
     * Existing contexts are retired, never resumed or replayed. */
    int (*recover_service)(struct render3d_service *, void *);
};
struct render3d_host {
    void *ctx;
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    uint64_t (*now_us)(void *);
    void (*yield)(void *);
};
/* One owner-supplied disjoint VRAM heap. It must already exclude scanout,
 * cursor, firmware, COB and the 2D offscreen reservation. No BAR alias is
 * another heap. Unsupported AGP never receives an allocation. */
struct render3d_service {
    void *drm; /* Exclusive private heap client of the shared DRM framework. */
    /* Optional trusted background allocation pacing; never a wire callback. */
    int (*allocation_checkpoint)(void *);
    struct render3d_host host;
    const struct render3d_backend *backend;
    void *device;
    uint32_t generation, next_handle, ram_bytes, heap_first, heap_end;
    uint32_t texture_first;
    /* fx-anim3d round 5: during a DRM OPEN with CIUKI_DRM_DESKTOP_TOKEN, the
     * off-screen rows the desktop's 2D cache keeps (abi.h, the OPEN's
     * resource): the backend's reserve leaves them to the 2D owner and
     * claims only the rest of the heap. 0 otherwise. */
    uint32_t keep_rows;
    /* fx-legacydrm round 5 (docs/design/mesa-drm-port.md L.10): during a
     * DRM OPEN only, true when it came through the present lease
     * (drm_dispatch_lease), its record has the flags member, and the
     * client is the leased mode's size and pixel format: the family's
     * open may lay the client out for its module's page flip
     * (CIUKI_DRM_INFO_PAGE_FLIP). false otherwise. */
    bool flip_lease;
    /* fx-q3scanout (owner decision 2026-12-04; drm.h "exclusive full-screen
     * front buffer"): during a DRM OPEN only, true when it came through the
     * present lease (drm_dispatch_lease), the client is the leased mode's
     * size and pixel format on a linear scanout and its frames need no
     * conversion (drm_frame_conversion): the client of an exclusive
     * full-screen lease, whose front buffer may be the scanout itself.
     * flip_lease is this plus a record that can carry the flip flag. false
     * otherwise (a window drawable, the desktop's client, a smaller mode). */
    bool screen_lease;
    /* fx-gpuhist round 19 (decision 1): during a DRM OPEN only, true when it
     * came through a window drawable (core/display_drawable.c: not the
     * present lease, not the desktop's own token). a->token is then the
     * drawable handle and a->width/height the drawable's size, and the
     * family lays out a client whose screen writes are bounded by the
     * desktop's boxes (drm_driver window_clip). false otherwise. */
    bool window_open;
    /* Transient OPEN hint, like window_open: a copied media application
     * needs the display/module lifetime but no Mesa framebuffer heap. */
    bool media_open;
    uint64_t sequence;
    bool admission, quarantined, busy;
    /* fx-q3exit: the DRM lifetime exclusion and the client's users.
     * drm_exclusive is held by a DRM client close (drm.c drm_close_service,
     * a CLOSE request, the reap of a dead lease), by round 3 (lead decision
     * 2026-11-23 12:14) an OPEN transaction through its publication or
     * rollback, and by the service teardown (render3d_close), also when no
     * client is open: Linux v6.1 drm_open and drm_release run under one
     * drm_global_mutex. drm_users counts the client requests, the reap's
     * lease validation and poll, and the other readers of the client now
     * (drm.c drm_use). The display worker's reap and the accelerator stop
     * of a mode change run in different threads and the driver's open and
     * close can block (attempt marker writes): one holder of the exclusion
     * at a time, and a client is never freed beside a user; a second
     * holder, or a close while the client is in use, is refused with EBUSY
     * (transient) and never re-enters the driver. A try-lock, never a
     * sleeping wait: the stop holds fbdev's presenter, which an OPEN's
     * reserve takes (fbdev_render3d_prepare). fx-revokebusy: the mode
     * change therefore waits, before its admission and without the
     * presenter, for the client transactions holding it (drm.c
     * drm_transactions, fbdev.c change_begin), bounded. */
    bool drm_exclusive;
    uint32_t drm_users;
    /* fx-drmrender (drm.c, abi.h CIUKI_DRM_RENDER_TOKEN): the DRM client
     * table besides `drm` (the primary client, the lease holder's, a window
     * drawable's or the desktop's): the render clients, Linux's files on
     * the render minor. Published and unpublished, read and freed under the
     * same lifetime exclusion and user references as `drm`. */
    void *drm_render[CIUKI_DRM_RENDER_CLIENTS];
    /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 3): why the
     * service is quarantined. close_refused: a DRM close the driver refused
     * (drm_reap, not a transient refusal); faulted: a device fault
     * (render3d_device_lost) or a failed driver poll. Only a refused close
     * without a fault may be re-qualified (render3d_close_refused_only). */
    bool close_refused, faulted;
    /* Owner proved reset/idle and retired every GPU obligation. The failed
     * service remains quarantined; transport replaces it with a fresh one. */
    bool hardware_retired;
    bool recovery_pending, recovery_admission, recovery_attempting, recovery_failed;
    bool drm_paused; /* retained owner: retry existing files while render admission is closed */
    unsigned head, queued;
    /* fx-glperf2 trial evidence: COPY jobs completed without device access,
     * deferred copies executed on demand, and scanout read-backs. */
    uint64_t deferred_copies, materialized_copies, captures;
    struct render3d_context contexts[R3D_CONTEXTS];
    struct render3d_job jobs[R3D_JOBS];
    /* Exactly 256 KiB staging; slot stride is aligned for request records. */
    _Alignas(8) unsigned char ring[R3D_JOBS][R3D_JOB_BYTES];
};
CKM_EXPORT_RETAINS(render3d, none) void render3d_init(struct render3d_service *, const struct render3d_host *, uint32_t,
                   const struct render3d_backend *, void *, struct render3d_extent);
/* Pass the descriptor of the already bound display owner; no PCI re-probe. */
void render3d_init_family(struct render3d_service *, const struct render3d_host *, uint32_t,
                         const struct render3d_family *, void *, struct render3d_extent);
void render3d_backend_caps(const struct render3d_service *, struct ciuki_r3d_caps *);
void render3d_query_caps(const struct render3d_service *, struct render3d_caps *);
CKM_EXPORT int render3d_create_context(struct render3d_service *, uint32_t, enum render3d_policy, uint32_t *);
int render3d_destroy_context(struct render3d_service *, uint32_t, uint32_t);
CKM_EXPORT int render3d_create_resource(struct render3d_service *, uint32_t, uint32_t,
    enum render3d_kind, uint32_t, uint32_t, const void *, size_t, uint32_t *);
/* Texture creation copies every row/mip. Updates create a new immutable
 * handle, then retire the old one; queued references survive retirement.
 * RGBA8888 is byte-ordered R,G,B,A. Other multi-byte input is little-endian.
 * Shadows/readback are packed ARGB8888, with consecutive canonical mips. */
CKM_EXPORT int render3d_create_texture(struct render3d_service *, uint32_t, uint32_t,
    const struct render3d_texture_desc *, uint32_t *);
CKM_EXPORT int render3d_texture_shape(const struct render3d_resource *);
CKM_EXPORT int render3d_validate_state(const struct render3d_request *);
int render3d_destroy_resource(struct render3d_service *, uint32_t, uint32_t, uint32_t);
int render3d_submit(struct render3d_service *, uint32_t, uint32_t,
                   const struct render3d_request *, size_t, struct render3d_fence *);
int render3d_step(struct render3d_service *);
int render3d_wait(struct render3d_service *, uint32_t, uint32_t, struct render3d_fence, uint32_t);
/* Synchronizes a device-resident attachment first (only when it is stale). */
int render3d_readback(struct render3d_service *, uint32_t, uint32_t, uint32_t, void *, size_t);
void render3d_process_exit(struct render3d_service *, uint32_t);
/* fx-gpuplat round 4 (core/render3d_transport.c): fn(arg) under the DRM
 * service reservation, re-entrant for its holder; thread context. */
CKM_EXPORT int w32_render3d_locked(int (*fn)(void *), void *arg);
/* Same reservation, but no wait while a display stop holds its presenter. */
CKM_EXPORT int w32_render3d_try_locked(int (*fn)(void *), void *arg);
/* Driver-window syscall/worker telemetry (core/render3d_transport.c),
 * exported for the loadable Savage owner; caller holds the service. */
CKM_EXPORT void w32_render3d_drm_report(uint32_t pid);
/* fx-kmod K2 (core/render3d_transport.c; docs/design/kernel-modules.md
 * KM10.4, KM10.7.1): the display module's unbind of the production service.
 * unbind_busy: step 1, no side effect, an application uses the module's 3D
 * (busy_3d). unbind: step 4, close and free the service; 0, or -errno with
 * the service retained (the binding stays QUARANTINED). references: the
 * service's and its DRM client's pointers into [lo, hi), the scanner of the
 * RETAINS table `render3d` (render3d_init stores the module's backend and
 * state; KM10.7: `<table>_references`); never waits, callable from the
 * unload scan. unbind_busy and unbind: thread context, never under the
 * fbdev presenter. */
bool w32_render3d_unbind_busy(void);
int w32_render3d_unbind(void);
unsigned render3d_references(uint32_t lo, uint32_t hi);
/* fx-glperf: the process owns a live, non-dying context of this service
 * generation (the wire arena retention test; no authority). */
bool render3d_client_owned(const struct render3d_service *, uint32_t);
/* fx-q3exit round 3: holds the DRM lifetime exclusion (drm_exclusive) for
 * the whole teardown, also with no client open, so an OPEN in flight (its
 * reserve, its driver open) is never overtaken (-EBUSY, transient) and an
 * OPEN after it finds the admission closed. */
CKM_EXPORT int render3d_close(struct render3d_service *);
/* fx-q3exit round 3: the DRM lifetime exclusion (render3d_service
 * drm_exclusive). true: taken; false: another holder (refuse, EBUSY). */
static inline bool render3d_drm_exclude(struct render3d_service *s)
{ return !__atomic_exchange_n(&s->drm_exclusive, true, __ATOMIC_SEQ_CST); }
static inline void render3d_drm_unexclude(struct render3d_service *s)
{ __atomic_store_n(&s->drm_exclusive, false, __ATOMIC_SEQ_CST); }
/* fx-q3exit: the close failed only because the service is quarantined for
 * the boot and nothing of it is in flight (render3d.c). */
CKM_EXPORT bool render3d_close_retained(const struct render3d_service *,int error);
/* Kernel owner only: retain common clients/resources under lifetime exclusion.
 * end(true) requires a source-qualified device reinitialization plus actual
 * pixel, DMA marker and decoder certificates for this same generation. */
CKM_EXPORT int render3d_recovery_begin(struct render3d_service *);
CKM_EXPORT int render3d_recovery_end(struct render3d_service *, bool certified);
/* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 3): as
 * render3d_close_retained, and the quarantine came only from a refused DRM
 * close (no device fault, no failed poll) whose client the close has since
 * ended. With the 2D owner's idle proof and no hardware fault (the owner's
 * check), render3d_close_requalified lifts that quarantine and closes the
 * service normally (its retained memory collected, the backend detached),
 * so the next mode qualifies 3D again; a real fault keeps it off. */
CKM_EXPORT bool render3d_close_refused_only(const struct render3d_service *,int error);
CKM_EXPORT int render3d_close_requalified(struct render3d_service *);
/* Private owner authority: all hardware writers stopped by a proved reset,
 * service reservation held, no request executing. Cancels jobs, closes DRM,
 * frees old attachments and detaches; leaves an empty software service
 * with monotonic handles/fences for a later fresh attachment. */
CKM_EXPORT int render3d_reset_retire(struct render3d_service *);
/* Built-in transport hook: revoke requests staged before reset retirement.
 * Service reservation held. No presenter, allocation or filesystem work. */
void render3d_service_revoked(struct render3d_service *);
/* Native/Win32 trusted adapter boundary: uses the already bound display
 * nomination, never chooses a family or grants a presentation lease. */
int render3d_native_prepare(void);
/* fx-glqual: the bound backend's admission_pending for the current mode.
 * fx-hlpanic: may sleep; thread context, interrupts enabled. */
bool render3d_native_pending(void);
int render3d_scanout(struct render3d_service *, uint32_t, const struct ciuki_w32_render3d_args *, const struct fb_device *);
/* fx-glwindow: the same completed-receipt proof as render3d_scanout, then
 * the backend's windowed copy. Boxes are clipped here to the framebuffer and
 * to the source placed at (x,y); empty boxes are dropped; the clipped count
 * is returned in *copied (0 copies nothing and succeeds). */
int render3d_scanout_window(struct render3d_service *, uint32_t, const struct ciuki_w32_render3d_args *,
                            const struct fb_device *, const struct render3d_window *, unsigned *copied);
int render3d_native_init(struct render3d_service *, const struct render3d_host *);
int render3d_native_refresh(struct render3d_service *);
/* Private fbdev exclusion; successful enter must pair with leave on the
 * same task. No allocation, file I/O or logging inside this interval. */
CKM_EXPORT int fbdev_render3d_enter(uint32_t);
CKM_EXPORT void fbdev_render3d_leave(void);
/* Private retained drawing claim; park releases presenter, not exclusion.
 * Resume is cleanup-capable after admission/lease revocation. */
CKM_EXPORT void fbdev_render3d_park(void);
/* fx-anim3d round 4: called just before park: true when nothing the client
 * queued writes the scanout, so the desktop's CPU presents may go through
 * the parked claim (fbdev.c present_begin_cpu). */
CKM_EXPORT void fbdev_render3d_park_screen(bool);
/* fx-q3scanout: inside a claim (enter/resume .. park/leave, presenter held):
 * the client queued or made a write of the whole visible scanout outside the
 * band writers (the swap of an exclusive full-screen client whose front
 * buffer is the scanout, a CPU write of that front buffer). The lease's
 * software pointer drops its saved pixels, which that write makes stale, and
 * is owed to the shown page (drawn again at the next proven park or the
 * claim's release). */
CKM_EXPORT void fbdev_render3d_scanout_written(void);
CKM_EXPORT int fbdev_render3d_resume(uint32_t);
/* Inside enter/leave only: yields the presenter mutex, keeps the job's claim. */
CKM_EXPORT void fbdev_render3d_yield(void);
/* fx-q3disp: the same release for one scheduler tick (task_sleep_ms(1)),
 * for waits on GPU backpressure that queued work covers. 0 when it slept. */
CKM_EXPORT int fbdev_render3d_sleep(void);
/* fx-gq3: the same release; `line` is logged with the presenter free and
 * the task sleeps flush_ms scheduler ticks (one at a time) so the log
 * writers run before the caller touches a hung engine again. */
CKM_EXPORT void fbdev_render3d_notice(const char *line, unsigned flush_ms);
CKM_EXPORT int fbdev_render3d_prepare(uint32_t);
/* fx-q3lease3: 2D for this generation ended without an accelerator and
 * nothing re-arms it before the next mode change: prepare cannot succeed. */
CKM_EXPORT bool fbdev_render3d_mode_refused(uint32_t);
CKM_EXPORT void fbdev_render3d_prepared(void);
/* A mode waiter requests cancellation; the pin remains valid for cleanup. */
CKM_EXPORT bool fbdev_render3d_interrupted(void);
/* Atomically acquire the pin and install a nonblocking cancellation/priority
 * handoff. Automatically unregistered by prepared(). */
CKM_EXPORT int fbdev_render3d_prepare_cancel(uint32_t,void (*)(void));
CKM_EXPORT int fbdev_render3d_cache(uint32_t, int (*)(void *, bool), void *, bool);
/* fx-gpuedges E1: a 3D session that takes video memory in its OPEN section
 * and gives it back in its CLOSE section goes through the presenter's
 * prepare step, as the Savage, Mach64, Matrox, Radeon, SiS, tdfx and
 * UniChrome owners do around their heap claim (reserve_heap/return_heap):
 * fbdev_render3d_prepare retires the resident 2D rows (sync, home, release)
 * before the owner claims, so the claim is never refused by a 2D heap that
 * overlaps it, and the next 2D query plans its rows from the registry
 * inventory around the 3D claim. Upstream reference: xorg-server 1.7.7
 * xf86Events.c xf86VTSwitch / exa_offscreen.c exaEnableDisableFBAccess:
 * the off-screen manager is emptied before another owner takes the video
 * memory and rebuilt from the current layout afterwards.
 * render3d_vram_enter: the pin, then the family's section; 0 with both held
 * (end them with render3d_vram_leave). A refused pin refuses the open. */
static inline int render3d_vram_enter(uint32_t generation, int (*enter)(uint32_t))
{
    int e = fbdev_render3d_prepare(generation);
    if (e) return e;
    e = enter(generation);
    if (e) fbdev_render3d_prepared();
    return e;
}
static inline void render3d_vram_leave(void (*leave)(void))
{
    leave();
    fbdev_render3d_prepared();
}
/* After a CLOSE section released the 3D claim (presenter free again): the
 * resident 2D rows a query planned around that claim are retired once more,
 * so the next query plans the whole extent instead of keeping the smaller
 * one until the next stop. Not inside a stop (the stop releases the rows
 * itself). A refused pin (the desktop is drawing, a mode change) leaves the
 * smaller extent for this activation only: nothing is reused across a stop. */
static inline void render3d_vram_returned(uint32_t generation)
{
    if (!fbdev_render3d_prepare(generation)) fbdev_render3d_prepared();
}
/* The lost-stop contract, one for every family (fx-chromerec Part 10,
 * review r7 finding 3; fx-q3exit lead decision 2026-11-23 11:16 item 1):
 * the stop of a 2D owner whose 3D device is lost (render3d_device_lost, a
 * faulted service) keeps the service, its client files and its memory, and
 * takes only its heap lease back through render3d_lease_retire with the 2D
 * owner's idle proof. It never sets hardware_retired, never closes the
 * service and never drops the consumer: only an owner reset (a fault
 * cleanup after a new activation reset the engine, as Savage's) or an
 * explicit recovery certificate does. The clients' files close through
 * their own exits (render3d_close/drm_reap while no recovery attempt runs).
 * accellost_owner_test.c proves it for every family it covers. */
CKM_EXPORT void render3d_device_lost(struct render3d_service *);
/* Private software slice; returns 1 when complete, 0 for another slice. */
CKM_EXPORT int render3d_scalar_slice(const struct render3d_request *, struct render3d_resource *const [R3D_REFS],
                          struct render3d_job *, const struct render3d_host *);
CKM_EXPORT int render3d_scalar_sample_slice(const struct render3d_request *, struct render3d_resource *const [R3D_REFS],
                                 struct render3d_job *, const struct render3d_host *);
/* Read-only boot oracle: one clear-based triangle on the half-pixel grid.
 * Rational edge weights avoid ordinary Q16 weight truncation. Offsets are
 * normalized UV Q16 and LOD Q8, bounded to the shared precision envelope. */
CKM_EXPORT int render3d_scalar_probe_pixel(const struct render3d_request *, struct render3d_resource *const [R3D_REFS],
    unsigned, unsigned, const int32_t [2][3], uint32_t *, uint32_t *);

/* fx-3dquar: the 3D-failure containment rule of fx-savage3d2, shared by every
 * family backend. A backend counts in its own `dirty` mask the shared
 * registers its job changed and has not yet restored and verified. A 3D
 * failure is CONTAINED when nothing is dirty, the engine wrote nothing
 * outside its attachments (no guard overrun) and the shared 2D engine is
 * proven idle (active, not quarantined, CPU-safe). Then only the 3D device
 * stops: during qualification it is REFUSED for this boot (the 2D engine,
 * the claims and the scratch are kept; the owner clears the marker and logs
 * result=refused); at run time it is LOST and the 2D engine keeps running.
 * Otherwise the failure is CHARGED: the 2D engine goes through its own fault
 * path and the owner retains the marker. A failed 2D self-test after a probe
 * is never contained: it is a 2D failure (the backend passes charge=true). */
enum render3d_fault { R3D_FAULT_REFUSED, R3D_FAULT_LOST, R3D_FAULT_CHARGED };
static inline bool render3d_contained(uint32_t dirty, bool guard_overrun, bool engine_idle)
{ return !dirty && !guard_overrun && engine_idle; }
static inline enum render3d_fault render3d_fault_decide(bool contained, bool qualifying)
{ return contained ? (qualifying ? R3D_FAULT_REFUSED : R3D_FAULT_LOST) : R3D_FAULT_CHARGED; }
/* The owner's result word: refused (contained) is distinct from failed
 * (charged or owner lost) and from a pre-engine refusal (blocked). */
static inline const char *render3d_probe_result(int error, bool lost, bool refused, const char *blocked)
{ return !error ? "qualified" : lost ? "failed" : refused ? "refused" : blocked; }
/* fx-t34: the backend line that last refused a state (diagnostics; logged by
 * render3d.c with the refused request). fx-kmod K2: a function, because a
 * module may not import mutable kernel data (KM4). */
CKM_EXPORT void render3d_note_refusal(unsigned line);
#endif
